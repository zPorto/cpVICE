// cpVICE - Vehicle tab, car theft tools: unlock the vehicle you aim at (once or automatically),
// mark a vehicle as yours for the session (not stolen, owned flag, no hotwire - NOT a save
// registration) and strip anti-theft trackers.
//
// Every engine route below is proven against game 1.0.2.1 before first use (docs/features/vehicle_theft.md):
//  * Natives: handler prologues byte-matched with native::Proven, and for the door/hotwire/stolen/
//    owned natives the worker each handler calls must reach the game's typed handle -> vehicle
//    lookup (0xD35050), so a handle that is not a vehicle is a no-op inside the game.
//  * Tracker removal: native 0xBAF45734DD937C4E -> worker 0x4AA5360 -> vehicle component lookup
//    0x4E68150 -> mod removal 0x3D1E200. The removal does NOT null-check the component and traps
//    (int3) when the game's parts-list pool is exhausted, so before each call we confirm the
//    vehicle (typed lookup + entity kind 2 + component present), that the tracker is installed,
//    and that the pool has room - the same checks the reference trainer makes.
//  * Aiming: camera read + asynchronous shape test, copied from movement.cpp (same proofs).
// Script thread only for anything that touches the game; menu callbacks queue script::Run jobs.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

using namespace cpv;

namespace {
namespace N {
constexpr uint64_t SET_DOORS_LOCKED = 0xF8A2AA2669087595;        // (Handle, int) 1 = unlocked
constexpr uint64_t SET_NEEDS_HOTWIRE_A = 0xE0EF4FFB6A7C23C7;     // (Handle, bool) flag bit 13
constexpr uint64_t SET_NEEDS_HOTWIRE_B = 0xEF7185CF3B34C7C6;     // (Handle, bool) flag bit 12
constexpr uint64_t SET_IS_STOLEN = 0x200DA36593CD037E;           // (Handle, bool) +0xE0 bit 3
constexpr uint64_t SET_OWNED_BY_PLAYER = 0x12C6863A44A5C057;     // (Handle, bool) +0xE0 bit 1
constexpr uint64_t SET_CAN_BE_STOLEN = 0x61DEA2C9752A9062;       // (Handle, bool) false sets +0xE0 bit 2
constexpr uint64_t REMOVE_VEHICLE_MOD = 0xBAF45734DD937C4E;      // (Handle, u32 mod hash)
constexpr uint64_t APPLY_PRESET = 0x6641A3E95C5A9BCF;            // (Handle, u32 preset hash) - showroom preset
constexpr uint64_t SET_SIREN = 0x1B9107B9A2DDFF65;               // (Handle, bool)
constexpr uint64_t SET_SIREN_EXTRA = 0x313396396BBC68B5;         // (Handle, bool) sent after the siren by the reference
// (Vec3 from, Vec3 to, int flags, Handle ignore, int options) -> int probe
constexpr uint64_t SHAPETEST_START = 0xC22B06F181160A27;
// (int probe, int* hit, Vec3* end, Vec3* normal, Handle* entity, bool) -> u32 0 gone/1 pending/2 ready
constexpr uint64_t SHAPETEST_RESULT = 0xAEF704E212175383;
}  // namespace N

// ---- proofs ----------------------------------------------------------------------------------
// Handler prologues on 1.0.2.1 (lock lea/call displacements wildcarded). The worker call sits at
// +0x31 for (Handle, int) handlers and +0x35 for (Handle, bool) handlers.
constexpr const char* kHandlerHInt =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 F8 10 00 8B 50 10 C5 F8 29 01 E8";
constexpr const char* kHandlerHBool =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 4C 24 20 C5 F8 10 00 83 78 10 00 0F 95 C2 C5 F8 29 01 E8";
constexpr const char* kProofStart =
    "56 57 48 83 EC 68 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 54 24 50 48 8D 4C 24 40 4C 8D 4C 24 30 C5 F8 10 48 10 44 8B 40 20 44 8B 50 38";
constexpr const char* kProofResult =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "83 78 28 00 4C 8B 50 20 4C 8B 48 18 4C 8B 40 10 48 8B 50 08 8B 08";
constexpr uint32_t kCamPlaneRva = 0x7F0FF0;
constexpr const char* kProofCamPlane =
    "48 63 15 ?? ?? ?? ?? 48 89 C8 C4 E2 79 18 0D ?? ?? ?? ?? C5 F8 57 C0 48 69 CA 30 07 00 00 "
    "48 8D 15 ?? ?? ?? ?? C4 E3 79 0C 84 11 F0 00 00 00 07 C5 F0 57 94 11 E0 00 00 00 C5 F8 59 C2 "
    "C5 FB 7C C0 C5 FB 7C C0 C5 F8 57 C1 C4 E3 69 21 C0 30 C5 F8 29 00 C3";
constexpr uint32_t kViewportStride = 0x730, kCamBack = 0xE0;

// Engine functions (RVAs on 1.0.2.1).
constexpr uint32_t kRvaVehFromHandle = 0xD35050;   // (Handle*) -> vehicle entity or 0 (type-checked)
constexpr const char* kProofVehFromHandle =
    "56 48 83 EC 20 E8 ?? ?? ?? ?? 48 85 C0 74 1E 48 89 C6 48 8B 00 BA A9 AA 20 F8 48 89 F1 FF 50 08 "
    "84 C0 74 09 48 89 F0 48 83 C4 20 5E C3";
// Door-lock value (read only, for break-in / diagnostics). SET_DOORS_LOCKED's worker 0xFC4FD0 calls
// 0xF7490(entity id) at +0x32 to get the vehicle's lock component, then tail-jumps (+0x4C) to the
// setter 0xFC5030, which compares (+0x6C) and stores (+0x9F) the value at [component+0xF4C].
// 0xF7490 is a leaf lookup (global tables only). The setter's "locked" mask is 0x1005A4
// (values 2, 5, 7, 8, 10, 20 count as locked at 0xFC51FC); 1 = unlocked.
constexpr uint32_t kRvaLockComp = 0xF7490, kRvaLockSet = 0xFC5030, kLockValueOff = 0xF4C;
constexpr const char* kProofLockComp =
    "B8 11 05 00 00 48 8D 15 ?? ?? ?? ?? C4 E2 78 F7 C1 4C 69 C0 38 02 00 00 41 8B 44 10 14 85 C0 74 41 "
    "4C 01 C2 44 0F B6 42 77 41 81 F8 FF 00 00 00 74 30 81 E1 FF FF 01 00 4C 8B 4A 20 0F AF C1 44 01 C0 "
    "41 0F B7 04 41 48 3D FF FF 00 00 74 13 48 8B 4A 30 41 C1 E0 04 4A 0F AF 44 01 08 4A 03 04 01 C3 31 C0 C3";
constexpr uint32_t kRvaRemoveWorker = 0x4AA5360;   // REMOVE_VEHICLE_MOD worker
constexpr const char* kProofRemoveWorker =
    "56 48 83 EC 30 48 8B 01 48 8B 49 08 48 89 44 24 20 48 89 4C 24 28 48 85 C0 74 2E 48 8D 4C 24 20 "
    "89 D6 E8 ?? ?? ?? ?? 48 85 C0 74 1D 8B 88 9C 00 00 00 E8 ?? ?? ?? ?? 48 89 C1 89 F2 45 31 C0 "
    "48 83 C4 30 5E E9";
constexpr uint32_t kRvaModComp = 0x4E68150;        // (u32 entity id) -> vehicle mod component or 0
constexpr const char* kProofModComp =
    "89 C8 25 00 00 3E 00 3D 00 00 04 00 75 ?? 81 E1 FF FF 01 00 0F AF 0D ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? "
    "83 C1 1E 0F B7 04 48 48 3D FF FF 00 00 74 ?? 48 8B 0D ?? ?? ?? ?? 48 0F AF 81 E8 01 00 00 "
    "48 03 81 E0 01 00 00 C3";
constexpr uint32_t kRvaModRemove = 0x3D1E200;      // (component, u32 mod, bool) mod removal
constexpr const char* kProofModRemove =
    "41 57 41 56 56 57 55 53 48 83 EC 68 48 89 CE 48 8B 49 08 44 89 C3 89 D5 E8 ?? ?? ?? ?? 48 85 C0 "
    "0F 84 ?? ?? ?? ?? 8B 8E 04 03 00 00 48 8B 96 08 03 00 00 41 89 E8 E8 ?? ?? ?? ?? 84 C0 "
    "0F 84 ?? ?? ?? ?? 48 8B 0D";
constexpr uint32_t kRvaModCatalog = 0xAB83EB8;     // mod catalog pointer (read by the removal at +0x43)
constexpr uint32_t kRvaPartsPool = 0x92E1398;      // parts-list pool pointer (read at +0x156)
constexpr uint32_t kRvaLockAcquire = 0x4B40, kRvaLockRelease = 0x4D9DAB0, kRvaLockObj = 0xAAD44E0;
constexpr const char* kProofLockAcquire = "41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C 48 8B 19";
constexpr const char* kProofLockRelease = "48 8B 01 FF 49 10 75 2A 49 B8 00 00 00 00 FF FF FF FF";

// Pools and entity -> Handle (vehicle_spawn.cpp proves the same function).
constexpr uint32_t kRvaVehPool = 0xABBE8C8, kRvaVehPoolSite = 0x8C36;   // pool ptr; game code reading it
constexpr uint32_t kRvaPedPool = 0xABB6918, kRvaPedPoolSite = 0x14CB;
constexpr uint32_t kRvaGuid = 0x2A6520;   // (entity, Handle* out, 2)
constexpr const char* kProofGuid =
    "41 56 56 57 53 48 83 EC 38 C5 F8 57 C0 48 89 D6 48 89 CF C5 F8 29 44 24 20 41 83 F8 02 74 20 "
    "41 83 F8 01 75 1E 48 89 F9";
// Preset route globals the reference checks before APPLY_PRESET (only plausibility).
constexpr uint32_t kRvaPresetA = 0xA922F18, kRvaPresetB = 0xA922F30;

// Vehicle mod component layout (from the removal at 0x3D1E200 and the reference's tracker scan).
constexpr uint32_t kCompEntity = 0x08, kCompPartsList = 0x290, kCompModCount = 0x304, kCompModList = 0x308;
// Installed mod def: +0x10 -> slot info (+0x0C u32 slot hash), +0x20 u32 mod hash.
constexpr uint32_t kTrackerSlot = 0x8C570222;
constexpr uint32_t kTrkIntegrated = 0x3A402C7E, kTrkAdvanced = 0xBCD8A25F, kTrkMilitary = 0x6CFDDD3E,
                   kTrkStandard = 0x8BC8BE8D;
constexpr int kKindVehicle = 2;
// Door lock values: 1 unlocked (reference), 2 locked (inferred: the worker accepts 0..0x14 and
// treats 5/7 as "needs hotwire", same scheme as GTA V where 2 = locked).
constexpr int kLockLocked = 2;

constexpr int kRayFlags = 0x3;    // map + vehicles: walls block the aim
constexpr int kRayOptions = 7;

CPV_STRINGS(kStrings) = {
    {"veh.x.theft", "Car theft", "Roubo de carros", "Robo de coches"},
    {"veh.x.theft.d", "Unlock, enter or lock cars, mark a car as yours (not stolen), strip trackers and fit a police look.", "Destranque, entre ou tranque carros, marque um carro como seu (não roubado), remova rastreadores e aplique visual de polícia.", "Abre, sube o cierra coches, marca un coche como tuyo (no robado), quita rastreadores y ponle aspecto policial."},
    {"veh.theft.sec.aim", "Aimed vehicle", "Veículo na mira", "Vehículo apuntado"},
    {"veh.theft.unlockaim", "Unlock aimed vehicle", "Destrancar veículo na mira", "Abrir vehículo apuntado"},
    {"veh.theft.unlockaim.d", "Unlocks the vehicle in the middle of the screen (up to 80 m) and removes the need to hotwire it.", "Destranca o veículo no centro da tela (até 80 m) e dispensa a ligação direta.", "Abre el vehículo del centro de la pantalla (hasta 80 m) y quita la necesidad de puentearlo."},
    {"veh.theft.autoaim", "Unlock while aiming", "Destrancar ao mirar", "Abrir al apuntar"},
    {"veh.theft.autoaim.d", "Any vehicle you point the camera at within 30 m is unlocked and can start without hotwiring.", "Qualquer veículo para o qual você apontar a câmera a até 30 m é destrancado e liga sem ligação direta.", "Cualquier vehículo al que apuntes con la cámara a menos de 30 m se abre y arranca sin puentear."},
    {"veh.theft.registeraim", "Mark aimed car as yours", "Marcar carro na mira como seu", "Marcar el apuntado como tuyo"},
    {"veh.theft.registeraim.d", "Same as 'Mark this car as yours' for the car you aim at: for this session it is not stolen and flagged as yours, unlocked, no hotwire, tracker off. Not a registration - nothing is saved.", "Igual a 'Marcar este carro como seu' no carro na mira: nesta sessão ele fica não roubado e marcado como seu, destrancado, sem ligação direta e sem rastreador. Não é um registro - nada é salvo.", "Igual que 'Marcar este coche como tuyo' en el coche apuntado: en esta sesión deja de ser robado y queda marcado como tuyo, abierto, sin puente y sin rastreador. No es un registro: no se guarda nada."},
    {"veh.theft.enteraim", "Get in aimed vehicle", "Entrar no veículo na mira", "Subir al vehículo apuntado"},
    {"veh.theft.enteraim.d", "Unlocks the vehicle you aim at and puts you in the driver's seat, if no one is driving it. Experimental.", "Destranca o veículo na mira e coloca você no banco do motorista, se ninguém estiver dirigindo. Experimental.", "Abre el vehículo apuntado y te sienta al volante, si nadie lo conduce. Experimental."},
    {"veh.theft.lockaim", "Lock aimed vehicle", "Trancar veículo na mira", "Cerrar vehículo apuntado"},
    {"veh.theft.lockaim.d", "Locks the doors of the vehicle you aim at. Experimental: the lock value is inferred.", "Tranca as portas do veículo na mira. Experimental: o valor da trava é deduzido.", "Cierra las puertas del vehículo apuntado. Experimental: el valor del cierre es deducido."},
    {"veh.theft.sec.near", "Nearby vehicles", "Veículos próximos", "Vehículos cercanos"},
    {"veh.theft.unlocknear", "Unlock nearest vehicle", "Destrancar veículo mais próximo", "Abrir el vehículo más cercano"},
    {"veh.theft.unlocknear.d", "Unlocks the closest vehicle within 15 m, preferring the one in front of you. No hotwiring needed. Experimental.", "Destranca o veículo mais próximo até 15 m, de preferência o da sua frente. Sem ligação direta. Experimental.", "Abre el vehículo más cercano a menos de 15 m, mejor el de delante. Sin puentear. Experimental."},
    {"veh.theft.warpnear", "Warp into nearest vehicle", "Teleportar p/ veículo próximo", "Teletransporte al más cercano"},
    {"veh.theft.warpnear.d", "Puts you in the driver's seat of the closest vehicle within 75 m with no driver (cars seen with a driver are skipped). Experimental.", "Coloca você ao volante do veículo mais próximo até 75 m sem motorista (carros com motorista são ignorados). Experimental.", "Te sienta al volante del vehículo más cercano a menos de 75 m sin conductor (se saltan los que llevan conductor). Experimental."},
    {"veh.theft.breakin", "No break-in needed", "Sem arrombamento", "Sin forzar cerraduras"},
    {"veh.theft.breakin.d", "On foot, vehicles within 8 m are kept unlocked and need no hotwire, so you open the door normally: no window smash, lockpick or alarm. Experimental.", "A pé, veículos a até 8 m ficam destrancados e sem ligação direta: você abre a porta normalmente, sem quebrar vidro, gazua ou alarme. Experimental.", "A pie, los vehículos a menos de 8 m quedan abiertos y sin puente: abres la puerta con normalidad, sin romper cristal, ganzúa ni alarma. Experimental."},
    {"veh.theft.sec.mine", "Your vehicle", "Seu veículo", "Tu vehículo"},
    {"veh.theft.lockmine", "Lock my vehicle", "Trancar meu veículo", "Cerrar mi vehículo"},
    {"veh.theft.lockmine.d", "Locks the doors of the vehicle you're in or used last. Experimental: the lock value is inferred.", "Tranca as portas do veículo em que você está ou usou por último. Experimental: valor deduzido.", "Cierra las puertas del vehículo en el que vas o usaste por última vez. Experimental: valor deducido."},
    {"veh.theft.police", "Police look", "Visual de polícia", "Aspecto policial"},
    {"veh.theft.police.d", "Gives the vehicle you're in one of the game's police looks and turns on the siren. Press again for the next look. Experimental.", "Aplica ao seu veículo um dos visuais de polícia do jogo e liga a sirene. Aperte de novo para o próximo. Experimental.", "Da a tu vehículo uno de los aspectos policiales del juego y enciende la sirena. Pulsa otra vez para el siguiente. Experimental."},
    {"veh.theft.register", "Mark this car as yours", "Marcar este carro como seu", "Marcar este coche como tuyo"},
    {"veh.theft.register.d", "Not a registration (no garage, insurance or save - that is 'Make this my primary vehicle'). For this session the car you're in is no longer stolen, is flagged as yours, unlocked, needs no hotwire and loses its tracker; works in any chapter.", "Não é um registro (sem garagem, seguro ou save - isso é 'Tornar este meu veículo principal'). Nesta sessão o carro em que você está deixa de ser roubado, fica marcado como seu, destrancado, sem ligação direta e sem rastreador; funciona em qualquer capítulo.", "No es un registro (sin garaje, seguro ni partida: eso es 'Hacer este mi vehículo principal'). En esta sesión el coche en el que vas deja de ser robado, queda marcado como tuyo, abierto, sin puente y sin rastreador; funciona en cualquier capítulo."},
    {"veh.theft.autoregister", "Auto-mark cars as yours", "Marcar carros como seus", "Marcar coches como tuyos"},
    {"veh.theft.autoregister.d", "Does 'Mark this car as yours' on every vehicle you get into (session only, nothing is registered or saved). Your saved personal vehicle is not changed.", "Faz 'Marcar este carro como seu' em todo veículo em que você entrar (só nesta sessão, nada é registrado nem salvo). Seu veículo pessoal salvo não muda.", "Hace 'Marcar este coche como tuyo' en cada vehículo al que subas (solo esta sesión, no se registra ni se guarda nada). Tu vehículo personal guardado no cambia."},
    {"veh.theft.sec.trk", "Trackers", "Rastreadores", "Rastreadores"},
    {"veh.theft.trkinfo", "Tracker in this vehicle", "Rastreador neste veículo", "Rastreador en este vehículo"},
    {"veh.theft.trkinfo.d", "The anti-theft tracker fitted to the vehicle you're in, if any.", "O rastreador antirroubo instalado no veículo em que você está, se houver.", "El rastreador antirrobo instalado en el vehículo en el que vas, si lo hay."},
    {"veh.theft.trkremove", "Remove tracker", "Remover rastreador", "Quitar rastreador"},
    {"veh.theft.trkremove.d", "Takes the tracker off the vehicle you're in, the game's own way. Some trackers are fixed and can't be removed.", "Tira o rastreador do veículo em que você está, do jeito do próprio jogo. Alguns são fixos e não saem.", "Quita el rastreador del vehículo en el que vas, a la manera del juego. Algunos son fijos y no se pueden quitar."},
    {"veh.theft.autotrk", "Auto-remove trackers", "Remover rastreadores sozinho", "Quitar rastreadores solo"},
    {"veh.theft.autotrk.d", "Strips the tracker from every vehicle you get into. A removed tracker stays removed.", "Remove o rastreador de todo veículo em que você entrar. O rastreador removido não volta.", "Quita el rastreador de cada vehículo al que subas. Un rastreador quitado no vuelve."},
    {"veh.theft.trk.o.none", "None", "Nenhum", "Ninguno"},
    {"veh.theft.trk.o.std", "Standard", "Padrão", "Estándar"},
    {"veh.theft.trk.o.adv", "Advanced", "Avançado", "Avanzado"},
    {"veh.theft.trk.o.mil", "Military", "Militar", "Militar"},
    {"veh.theft.trk.o.int", "Integrated", "Integrado", "Integrado"},
    {"veh.theft.trk.o.out", "Not in a vehicle", "Fora de veículo", "Sin vehículo"},
    {"veh.theft.trk.o.unk", "Unknown", "Desconhecido", "Desconocido"},
    {"veh.theft.msg.noaim", "No vehicle in the middle of the screen.", "Nenhum veículo no centro da tela.", "No hay ningún vehículo en el centro de la pantalla."},
    {"veh.theft.msg.nocam", "Camera could not be read.", "Não foi possível ler a câmera.", "No se pudo leer la cámara."},
    {"veh.theft.msg.unlocked", "Vehicle unlocked.", "Veículo destrancado.", "Vehículo abierto."},
    {"veh.theft.msg.registered", "Marked as yours, not stolen (this session, not saved).", "Marcado como seu, não roubado (nesta sessão, não salvo).", "Marcado como tuyo, no robado (esta sesión, no se guarda)."},
    {"veh.theft.msg.need", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Sube a un vehículo primero."},
    {"veh.theft.msg.notrk", "This vehicle has no tracker.", "Este veículo não tem rastreador.", "Este vehículo no tiene rastreador."},
    {"veh.theft.msg.trksent", "Removing the tracker...", "Removendo o rastreador...", "Quitando el rastreador..."},
    {"veh.theft.msg.trkgone", "Tracker removed.", "Rastreador removido.", "Rastreador quitado."},
    {"veh.theft.msg.trkfixed", "This tracker is fixed and can't be removed.", "Este rastreador é fixo e não pode ser removido.", "Este rastreador es fijo y no se puede quitar."},
    {"veh.theft.msg.seattaken", "Someone is driving that vehicle.", "Alguém está dirigindo esse veículo.", "Alguien conduce ese vehículo."},
    {"veh.theft.msg.locked", "Vehicle locked.", "Veículo trancado.", "Vehículo cerrado."},
    {"veh.theft.msg.nolast", "No recent vehicle.", "Nenhum veículo recente.", "No hay ningún vehículo reciente."},
    {"veh.theft.msg.wait", "One per second - try again.", "Um por segundo - tente de novo.", "Uno por segundo: inténtalo de nuevo."},
    {"veh.theft.msg.nonear", "No vehicle within %d m.", "Nenhum veículo a até %d m.", "Ningún vehículo a menos de %d m."},
    {"veh.theft.msg.nofree", "No vehicle with a free driver's seat within %d m.", "Nenhum veículo com banco do motorista livre a até %d m.", "Ningún vehículo con el asiento del conductor libre a menos de %d m."},
    {"veh.theft.msg.unlockednear", "Unlocked the vehicle %d m away.", "Veículo a %d m destrancado.", "Vehículo a %d m abierto."},
    {"veh.theft.msg.nomods", "This vehicle can't be modified.", "Este veículo não pode ser modificado.", "Este vehículo no se puede modificar."},
    {"veh.theft.msg.nopolice", "No police look for this model: siren turned on only.", "Sem visual de polícia para este modelo: só a sirene foi ligada.", "No hay aspecto policial para este modelo: solo se encendió la sirena."},
    {"veh.theft.msg.police", "Police look: %s (%d/%d).", "Visual de polícia: %s (%d/%d).", "Aspecto policial: %s (%d/%d)."},
    {"veh.theft.more", "Police look, personal vehicle & impound", "Visual de polícia, veículo pessoal e pátio", "Aspecto policial, vehículo personal y depósito"},
    {"veh.theft.more.d", "Police look for your car, plus the options that change your save: primary personal vehicle and free impound reclaim.", "Visual de polícia para o seu carro e as opções que alteram o save: veículo pessoal principal e retirada grátis do pátio.", "Aspecto policial para tu coche y las opciones que cambian la partida: vehículo personal principal y recogida gratis del depósito."},
    {"veh.theft.sec.save", "Changes your save", "Altera o seu save", "Cambia tu partida"},
    {"veh.theft.pvinfo", "Primary personal vehicle", "Veículo pessoal principal", "Vehículo personal principal"},
    {"veh.theft.pvinfo.d", "The car the game keeps as your character's personal vehicle (read from your inventory).", "O carro que o jogo guarda como veículo pessoal do seu personagem (lido do inventário).", "El coche que el juego guarda como vehículo personal de tu personaje (leído del inventario)."},
    {"veh.theft.pv.o.none", "None", "Nenhum", "Ninguno"},
    {"veh.theft.pv.o.unk", "Unknown", "Desconhecido", "Desconocido"},
    {"veh.theft.pvset", "Make this my primary vehicle", "Tornar este meu veículo principal", "Hacer este mi vehículo principal"},
    {"veh.theft.pvset.d", "EXPERIMENTAL - changes your save (this is the real registration). Save manually first. Replaces your character's primary personal vehicle with the model you're in and links it to this car. Needs the personal-vehicle storage the story unlocks; early in the story (chapter 1) the game may refuse. Press twice to confirm.", "EXPERIMENTAL - altera o seu save (este é o registro de verdade). Salve manualmente antes. Troca o veículo pessoal principal do personagem pelo modelo em que você está e o liga a este carro. Precisa do depósito de veículo pessoal que a história libera; no início (capítulo 1) o jogo pode recusar. Aperte duas vezes para confirmar.", "EXPERIMENTAL - cambia tu partida (este es el registro de verdad). Guarda a mano antes. Cambia el vehículo personal principal de tu personaje por el modelo en el que vas y lo enlaza a este coche. Necesita el almacén de vehículo personal que desbloquea la historia; al principio (capítulo 1) el juego puede negarse. Pulsa dos veces para confirmar."},
    {"veh.theft.impinfo", "Impound", "Pátio", "Depósito"},
    {"veh.theft.impinfo.d", "Vehicles the game holds in the impound, and ones ready to reclaim (updated by Free impound reclaim).", "Veículos retidos no pátio e os prontos para retirar (atualizado por Retirada grátis do pátio).", "Vehículos retenidos en el depósito y los listos para recoger (se actualiza con Recogida gratis)."},
    {"veh.theft.imp.fmt", "%d impounded, %d reclaimable", "%d no pátio, %d para retirar", "%d en depósito, %d para recoger"},
    {"veh.theft.reclaim", "Free impound reclaim", "Retirada grátis do pátio", "Recogida gratis del depósito"},
    {"veh.theft.reclaim.d", "EXPERIMENTAL - changes your save. Save manually first. Sets every game fee (impound, tow, hospital...) to $0 for this session and clears your cash debt, so impounded cars come back for free. Press twice to confirm.", "EXPERIMENTAL - altera o seu save. Salve manualmente antes. Zera toda taxa do jogo (pátio, guincho, hospital...) nesta sessão e quita sua dívida, para retirar carros do pátio de graça. Aperte duas vezes para confirmar.", "EXPERIMENTAL - cambia tu partida. Guarda a mano antes. Pone a $0 todas las tarifas del juego (depósito, grúa, hospital...) en esta sesión y borra tu deuda, para recoger gratis los coches del depósito. Pulsa dos veces para confirmar."},
    {"veh.theft.feerestore", "Restore fees", "Restaurar taxas", "Restaurar tarifas"},
    {"veh.theft.feerestore.d", "Puts the game's fee prices back to normal.", "Volta as taxas do jogo ao normal.", "Devuelve las tarifas del juego a la normalidad."},
    {"veh.theft.msg.pvdone", "%s is now your primary personal vehicle.", "%s agora é seu veículo pessoal principal.", "%s es ahora tu vehículo personal principal."},
    {"veh.theft.msg.pvbusy", "Already changing your personal vehicle - wait a moment.", "Já trocando seu veículo pessoal - aguarde.", "Ya se está cambiando tu vehículo personal: espera un momento."},
    {"veh.theft.msg.pvwait", "Changing your personal vehicle...", "Trocando seu veículo pessoal...", "Cambiando tu vehículo personal..."},
    {"veh.theft.msg.pvnoitem", "This model can't be a personal vehicle.", "Este modelo não pode ser veículo pessoal.", "Este modelo no puede ser vehículo personal."},
    {"veh.theft.msg.pvnobox", "Your personal-vehicle storage isn't available yet (story progress).", "O depósito de veículo pessoal ainda não está disponível (progresso da história).", "El almacén de vehículo personal aún no está disponible (progreso de la historia)."},
    {"veh.theft.msg.pvrefused", "The game refused the personal vehicle change.", "O jogo recusou a troca do veículo pessoal.", "El juego rechazó el cambio de vehículo personal."},
    {"veh.theft.msg.feescan", "Looking up the game's fees...", "Procurando as taxas do jogo...", "Buscando las tarifas del juego..."},
    {"veh.theft.msg.reclaim", "%d fee price(s) at $0. Impound: %d, reclaimable: %d.", "%d taxa(s) a $0. Pátio: %d, para retirar: %d.", "%d tarifa(s) a $0. Depósito: %d, para recoger: %d."},
    {"veh.theft.msg.debtrefused", "The game refused clearing the debt.", "O jogo recusou quitar a dívida.", "El juego rechazó borrar la deuda."},
    {"veh.theft.msg.feerestored", "Fees restored.", "Taxas restauradas.", "Tarifas restauradas."},
    {"veh.theft.msg.trkbusy", "The game can't take more part changes right now. Try again in a moment.", "O jogo não aceita mais trocas de peças agora. Tente de novo em instantes.", "El juego no admite más cambios de piezas ahora. Inténtalo de nuevo en un momento."},
};

// ---- proven routes ---------------------------------------------------------------------------
enum Proof { kUnlock, kRegister, kTracker, kAim, kPool, kPolice, kPv, kFees, kProofCount };
bool ProvePv();
bool ProveFees();
std::atomic<int> g_proof[kProofCount];   // 0 unknown, 1 ok, 2 failed

struct Engine {
  uintptr_t vehFromHandle = 0, modComp = 0, lock = 0, unlock = 0, lockObj = 0;
  uintptr_t catalog = 0, pool = 0;
  uintptr_t camIdx = 0, camBase = 0;
  uintptr_t guid = 0, vehPool = 0, pedPool = 0;
  uintptr_t lockComp = 0;
} E;

// Handler proven + its worker (call at `callOff`) reaches the typed vehicle lookup at `lookupOff`.
bool ProveVehNative(uint64_t hash, const char* pattern, int callOff, int lookupOff) {
  const uintptr_t h = native::Proven(hash, pattern);
  if (!h) return false;
  const uintptr_t worker = mem::CallTarget(h + callOff);
  if (!game::InText(worker) || mem::GetOr<uint8_t>(worker + lookupOff, 0) != 0xE8) return false;
  return mem::CallTarget(worker + lookupOff) == E.vehFromHandle;
}

bool ProveLookup() {
  if (!E.vehFromHandle) E.vehFromHandle = ent::Fn("theft.vehfromhandle", kRvaVehFromHandle, kProofVehFromHandle);
  return E.vehFromHandle != 0;
}

bool ProveLock() {
  if (E.lockObj) return true;
  if (!native::Proven(N::REMOVE_VEHICLE_MOD, kHandlerHInt)) return false;
  E.lock = ent::Fn("theft.lock", kRvaLockAcquire, kProofLockAcquire);
  E.unlock = ent::Fn("theft.unlock", kRvaLockRelease, kProofLockRelease);
  if (!E.lock || !E.unlock) return false;
  // The removal handler itself takes this lock: lea rdi,[lock] at +0x0F, call acquire at +0x19,
  // jmp release at +0x3F.
  const uintptr_t h = (uintptr_t)native::Get(N::REMOVE_VEHICLE_MOD);
  if (!h || mem::RelTarget(h + 0x0F, 3, 7) != game::Rva(kRvaLockObj) || mem::CallTarget(h + 0x19) != E.lock ||
      mem::GetOr<uint8_t>(h + 0x3F, 0) != 0xE9 || mem::RelTarget(h + 0x3F, 1, 5) != E.unlock)
    return false;
  E.lockObj = game::Rva(kRvaLockObj);
  return true;
}

// Optional: lock-value read (break-in decides from it; logs show it). Never greys a row.
bool ProveLockValue() {
  static std::atomic<int> state{0};
  const int st = state.load();
  if (st) return st == 1;
  if (!game::Ready()) return false;
  bool ok = false;
  const uintptr_t h = native::Proven(N::SET_DOORS_LOCKED, kHandlerHInt);
  const uintptr_t worker = h ? mem::CallTarget(h + 0x31) : 0;
  const uintptr_t comp = ent::Fn("theft.lockcomp", kRvaLockComp, kProofLockComp);
  const uintptr_t set = game::Rva(kRvaLockSet);
  if (worker && comp && set && game::InText(worker)) {
    ok = mem::Match(worker, "56 48 83 EC 30 48 8B 01 48 8B 49 08") &&
         mem::GetOr<uint8_t>(worker + 0x32, 0) == 0xE8 && mem::CallTarget(worker + 0x32) == comp &&
         mem::GetOr<uint8_t>(worker + 0x4C, 0) == 0xE9 && mem::RelTarget(worker + 0x4C, 1, 5) == set &&
         mem::Match(set + 0x6C, "41 39 BE 4C 0F 00 00") && mem::Match(set + 0x9F, "41 89 BE 4C 0F 00 00");
  }
  if (ok) E.lockComp = comp;
  Log("veh.theft: door-lock value read %s", ok ? "proven" : "not proven - break-in resends on a timer only");
  state = ok ? 1 : 2;
  return ok;
}

std::recursive_mutex g_proofMx;   // proofs run from the menu thread and the script thread
bool Check(Proof p) {
  int st = g_proof[p].load();
  if (st) return st == 1;
  if (!game::Ready()) return false;
  std::lock_guard lk(g_proofMx);
  st = g_proof[p].load();
  if (st) return st == 1;
  bool ok = false;
  switch (p) {
    case kUnlock:
      ok = ProveLookup() && ProveLock() &&
           ProveVehNative(N::SET_DOORS_LOCKED, kHandlerHInt, 0x31, 0x22) &&
           ProveVehNative(N::SET_NEEDS_HOTWIRE_A, kHandlerHBool, 0x35, 0x22) &&
           ProveVehNative(N::SET_NEEDS_HOTWIRE_B, kHandlerHBool, 0x35, 0x22);
      break;
    case kRegister:
      ok = Check(kUnlock) &&
           ProveVehNative(N::SET_IS_STOLEN, kHandlerHBool, 0x35, 0x2A) &&
           ProveVehNative(N::SET_OWNED_BY_PLAYER, kHandlerHBool, 0x35, 0x2A) &&
           native::Proven(N::SET_CAN_BE_STOLEN, kHandlerHBool) != 0;
      break;
    case kTracker: {
      ok = ProveLookup() && ProveLock();
      const uintptr_t h = ok ? native::Proven(N::REMOVE_VEHICLE_MOD, kHandlerHInt) : 0;
      const uintptr_t w = ent::Fn("theft.rmworker", kRvaRemoveWorker, kProofRemoveWorker);
      E.modComp = ent::Fn("theft.modcomp", kRvaModComp, kProofModComp);
      const uintptr_t r = ent::Fn("theft.modremove", kRvaModRemove, kProofModRemove);
      ok = ok && h && w && E.modComp && r &&
           mem::CallTarget(h + 0x31) == w &&                    // handler -> worker
           mem::CallTarget(w + 0x22) == E.vehFromHandle &&     // worker: typed vehicle lookup
           mem::CallTarget(w + 0x32) == E.modComp &&           // worker: mod component
           mem::RelTarget(w + 0x44, 1, 5) == r &&              // worker tail-jumps to the removal
           // the mod component lookup uses the kind-2 component directory, component 0x1E
           mem::RelTarget(E.modComp + 0x14, 3, 7) == game::Rva(0xABBDFE4) &&
           mem::RelTarget(E.modComp + 0x1B, 3, 7) == game::Rva(0xABBDFF0) &&
           mem::RelTarget(E.modComp + 0x31, 3, 7) == game::Rva(0xABBE000) &&
           // removal: catalog read, per-vehicle parts list, pool and its "full" trap
           mem::RelTarget(r + 0x43, 3, 7) == game::Rva(kRvaModCatalog) &&
           mem::Match(r + 0x10F, "48 8B 8E 90 02 00 00") &&
           mem::Match(r + 0x156, "48 8B 0D") && mem::RelTarget(r + 0x156, 3, 7) == game::Rva(kRvaPartsPool) &&
           mem::Match(r + 0x16B, "3D FE FF 01 00");
      if (ok) { E.catalog = game::Rva(kRvaModCatalog); E.pool = game::Rva(kRvaPartsPool); }
      break;
    }
    case kAim: {
      const uintptr_t fn = game::Rva(kCamPlaneRva);
      if (fn && mem::Match(fn, kProofCamPlane)) {
        E.camIdx = mem::RelTarget(fn, 3, 7);
        E.camBase = mem::RelTarget(fn + 0x1E, 3, 7);
        ok = game::InImage(E.camIdx) && game::InImage(E.camBase);
      }
      ok = ok && Check(kUnlock) && native::Proven(N::SHAPETEST_START, kProofStart) &&
           native::Proven(N::SHAPETEST_RESULT, kProofResult);
      break;
    }
    case kPool: {
      // Vehicle / ped pool globals, taken from game code that reads them, + entity -> Handle.
      const uintptr_t vs = game::Rva(kRvaVehPoolSite), ps = game::Rva(kRvaPedPoolSite);
      E.guid = ent::Fn("theft.guid", kRvaGuid, kProofGuid);
      ok = Check(kUnlock) && E.guid && vs && ps &&
           mem::Match(vs, "48 8B 0D ?? ?? ?? ?? 89 D0 25 FF FF 01 00 4C 8B 41 28") &&
           mem::RelTarget(vs, 3, 7) == game::Rva(kRvaVehPool) &&
           mem::Match(ps, "48 8B 05 ?? ?? ?? ?? 89 CA 81 E2 FF FF 01 00 4C 8B 40 28 45 8B 04 90 C4") &&
           mem::RelTarget(ps, 3, 7) == game::Rva(kRvaPedPool);
      if (ok) { E.vehPool = game::Rva(kRvaVehPool); E.pedPool = game::Rva(kRvaPedPool); }
      break;
    }
    case kPolice:
      ok = ProveLookup() && ProveLock() && ProveVehNative(N::APPLY_PRESET, kHandlerHInt, 0x31, 0x22) &&
           native::Proven(N::SET_SIREN, kHandlerHBool) != 0 && native::Proven(N::SET_SIREN_EXTRA, kHandlerHBool) != 0;
      break;
    case kPv: ok = ProvePv(); break;
    case kFees: ok = ProveFees(); break;
    default: break;
  }
  if (!ok) Log("veh.theft: route %d not proven on this game build - its items are off", (int)p);
  g_proof[p] = ok ? 1 : 2;
  return ok;
}

// ---- engine helpers (script thread) ------------------------------------------------------------
struct Locked {
  bool held = false;
  Locked() { held = E.lockObj && ent::Call(E.lock, nullptr, {E.lockObj}); }
  ~Locked() { if (held) ent::Call(E.unlock, nullptr, {E.lockObj}); }
};

// Vehicle entity behind a handle, through the game's own typed lookup. 0 if it is not a vehicle.
uintptr_t VehEntity(Handle h) {
  if (!h.Valid() || !E.vehFromHandle) return 0;
  alignas(16) Handle copy = h;
  uint64_t e = 0;
  if (!ent::Invoke(E.vehFromHandle, &e, &copy)) return 0;
  if (!ent::Ok((uintptr_t)e)) return 0;
  const uint32_t id = ent::Id((uintptr_t)e);
  if (ent::Kind(id) != kKindVehicle || ent::Slot(id) == 0x1FFFF) return 0;
  return (uintptr_t)e;
}

// Mod component of a vehicle entity (the one the removal works on). 0 if missing.
uintptr_t ModComp(uintptr_t veh) {
  uint64_t c = 0;
  if (!veh || !ent::Invoke(E.modComp, &c, (uint64_t)ent::Id(veh))) return 0;
  if (!ent::Ok((uintptr_t)c)) return 0;
  if ((ent::Rd<uint64_t>((uintptr_t)c + kCompEntity) & ~0xFull) != veh) return 0;   // back-pointer
  return (uintptr_t)c;
}

// ---- vehicle pool, seats, models (EXPERIMENTAL: layouts from the reference, see vehicle_theft.md) ----
// Pool object (reference fn 0x180161F20): +0 items, +8 u32 stride, +0xC u32 count, +0x28 u32 flags[],
// +0x30 u32 mask; slot i is live when (flags[i] & mask) == mask. Entity coords at +0x70:
// {float x, y, z, i16 dx, i16 dy}, x += dx*32, y += dy*32 (reference fn 0x180162BC0, NATIVES.md).
bool EntityPos(uintptr_t e, Vec3& out) {
  uint8_t b[16];
  if (!mem::Read(e + 0x70, b, sizeof b)) return false;
  float x, y, z;
  int16_t dx, dy;
  std::memcpy(&x, b, 4); std::memcpy(&y, b + 4, 4); std::memcpy(&z, b + 8, 4);
  std::memcpy(&dx, b + 12, 2); std::memcpy(&dy, b + 14, 2);
  x += dx * 32.f;
  y += dy * 32.f;
  out = Vec3{x, y, z};
  // x/y bounds as the reference's reader (+-200000, 0x18063B9A0); z kept plausible.
  return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::fabs(x) < 200000.f &&
         std::fabs(y) < 200000.f && z > -2000.f && z < 20000.f;
}

bool IsZero(const Vec3& v) { return v.x == 0.f && v.y == 0.f && v.z == 0.f; }

// Where the player is, for the nearby searches. Read like the vehicles (entity+0x70), as the
// reference's nearest-vehicle search does (0x1804A9F03: local player -> 0x180162BC0). The
// snapshot's position (native 0x27306B56B7FA2D4E) came back as 0,0,0 in game, which put the
// search centre at the map origin; it is only a fallback now. `mine` = your vehicle entity or 0.
// Caller holds the native lock.
bool PlayerPos(uintptr_t mine, Vec3& out, const char*& src) {
  if (mine && EntityPos(mine, out) && !IsZero(out)) { src = "your vehicle"; return true; }
  const uintptr_t me = ent::LocalPlayer();
  if (me && EntityPos(me, out) && !IsZero(out)) { src = "player entity"; return true; }
  const world::Snapshot s = world::Snap();
  if (s.valid && !IsZero(s.pos) && std::isfinite(s.pos.x) && std::isfinite(s.pos.y) && std::isfinite(s.pos.z)) {
    out = s.pos;
    src = "coords native";
    return true;
  }
  src = me ? "none (player entity position unreadable)" : "none (no player entity)";
  return false;
}

// Door-lock value of a vehicle entity (0..20, 1 = unlocked) or -1 if unknown. Caller holds the lock.
int LockValue(uintptr_t e) {
  if (!E.lockComp || !e) return -1;
  uint64_t c = 0;
  if (!ent::Invoke(E.lockComp, &c, (uint64_t)ent::Id(e)) || !ent::Ok((uintptr_t)c)) return -1;
  if ((ent::Rd<uint64_t>((uintptr_t)c + 8) & ~0xFull) != e) return -1;   // the setter's own check
  const uint32_t v = ent::Rd<uint32_t>((uintptr_t)c + kLockValueOff, 0xFFFFFFFF);
  return v <= 0x14 ? (int)v : -1;
}

// Calls f(entity) for every live vehicle. Caller holds the native lock. False if the pool looks wrong.
template <class F> bool ForEachVehicle(F f) {
  const uintptr_t p = ent::RdPtr(E.vehPool);
  if (!p) return false;
  const uintptr_t items = ent::RdPtr(p), flags = ent::RdPtr(p + 0x28);
  const uint32_t stride = ent::Rd<uint32_t>(p + 0x08), count = ent::Rd<uint32_t>(p + 0x0C);
  const uint32_t mask = ent::Rd<uint32_t>(p + 0x30);
  if (!items || !flags || stride < 0x100 || stride > 0x10000 || count == 0 || count > 0x40000 || !mask) {
    static bool once = false;
    if (!once) {
      once = true;
      Log("veh.theft: vehicle pool header rejected (items %p flags %p stride %X count %u mask %X)", (void*)items,
          (void*)flags, stride, count, mask);
    }
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    if ((ent::Rd<uint32_t>(flags + 4ull * i) & mask) != mask) continue;
    const uintptr_t e = items + (uintptr_t)i * stride;
    const uint32_t id = ent::Id(e);
    if (ent::Slot(id) != i || ent::Kind(id) != kKindVehicle) continue;
    f(e);
  }
  return true;
}

uintptr_t Archetype(uintptr_t e) { return ent::RdPtr(e + 0x20); }
bool IsRail(uintptr_t e) {
  const uintptr_t a = Archetype(e);
  return a && (ent::Rd<uint8_t>(a + 0x3DA) & 0x1F) == 0x15;
}
uint32_t ModelOf(uintptr_t e) {
  const uintptr_t a = Archetype(e);
  return a ? ent::Rd<uint32_t>(a + 0x68) : 0;
}
Handle ToHandle(uintptr_t e) {
  alignas(16) Handle h;
  if (!E.guid || !ent::Invoke(E.guid, nullptr, e, &h, 2)) return {};
  return h;
}

// Same test as game code at 0x14CB: a ped id is live if its pool slot is in use and the
// generation bits match.
bool PedAlive(uint32_t id) {
  const uintptr_t p = ent::RdPtr(E.pedPool);
  if (!p) return true;   // unknown: assume someone is there
  const uint32_t count = ent::Rd<uint32_t>(p + 0x0C), mask = ent::Rd<uint32_t>(p + 0x30);
  const uintptr_t flags = ent::RdPtr(p + 0x28);
  const uint32_t slot = id & 0x1FFFF;
  if (!flags || count == 0 || count > 0x40000 || slot >= count) return true;
  const uint32_t f = ent::Rd<uint32_t>(flags + 4ull * slot);
  if (mask & ~f) return false;
  return (f & 0x7FE0000) == (id & 0xFFFE0000);
}

enum class Seat { Free, Taken, Unknown };
// Driver seat: seat component 0x77, back-pointer at +8, driver ped id at +0x84 (0x1FFFF = empty).
Seat DriverSeat(uintptr_t e) {
  const uintptr_t c = ent::Component(e, 0x77);
  if (!c || (ent::Rd<uint64_t>(c + 8) & ~0xFull) != e) return Seat::Unknown;
  const uint32_t id = ent::Rd<uint32_t>(c + 0x84, 0xFFFFFFFF);
  if (id == 0xFFFFFFFF) return Seat::Unknown;
  if (ent::Slot(id) == 0x1FFFF) return Seat::Free;
  return PedAlive(id) ? Seat::Taken : Seat::Free;
}

enum Trk { kTrkNone = 0, kTrkStd, kTrkAdv, kTrkMil, kTrkInt, kTrkUnknown = -1 };
int TrkKind(uint32_t mod) {
  switch (mod) {
    case kTrkIntegrated: return kTrkInt;
    case kTrkAdvanced: return kTrkAdv;
    case kTrkMilitary: return kTrkMil;
    default: return kTrkStd;   // any other mod in the tracker slot (0x8BC8BE8D is the standard one)
  }
}

// Installed tracker of a mod component. Returns kTrkNone / a kind, or kTrkUnknown if unreadable.
int FindTracker(uintptr_t comp, uint32_t& mod, bool& removable) {
  mod = 0; removable = false;
  const uint32_t n = ent::Rd<uint32_t>(comp + kCompModCount, 0xFFFFFFFF);
  if (n == 0) return kTrkNone;
  if (n > 0x1FF) return kTrkUnknown;
  const uintptr_t list = ent::RdPtr(comp + kCompModList);
  if (!list) return kTrkUnknown;
  for (uint32_t i = 0; i < n; ++i) {
    const uintptr_t def = ent::RdPtr(list + 8ull * i);
    if (!def) continue;
    const uintptr_t slot = ent::RdPtr(def + 0x10);
    if (!slot || ent::Rd<uint32_t>(slot + 0x0C) != kTrackerSlot) continue;
    mod = ent::Rd<uint32_t>(def + 0x20);
    removable = ent::Rd<uint8_t>(def + 0x19) == 1;   // the removal requires this flag == 1
    return TrkKind(mod);
  }
  return kTrkNone;
}

// Room for one more parts list: the vehicle already has one, or the pool has a free slot
// (and some margin). Without this the removal traps (int3) inside the game.
bool PoolHasRoom(uintptr_t comp) {
  const uint64_t own = ent::Rd<uint64_t>(comp + kCompPartsList, 1);
  if (own) return ent::Ok((uintptr_t)own);
  if (!ent::RdPtr(E.catalog)) return false;
  const uintptr_t p = ent::RdPtr(E.pool);
  if (!p || !ent::RdPtr(p) || !ent::RdPtr(p + 0x28)) return false;
  const uint32_t stride = ent::Rd<uint32_t>(p + 0x08), count = ent::Rd<uint32_t>(p + 0x0C);
  const uint32_t used = ent::Rd<uint32_t>(p + 0x10, 0xFFFFFFFF), head = ent::Rd<uint32_t>(p + 0x20, 0x1FFFE);
  if (stride < 0x810 || count == 0 || count > 0x40000) return false;
  if (head == 0x1FFFE || head >= count) return false;
  return used < count && used + 8 < count;
}

void Unlock(Handle v) {
  native::Call(N::SET_DOORS_LOCKED, v, 1);
  native::Call(N::SET_NEEDS_HOTWIRE_A, v, false);
  native::Call(N::SET_NEEDS_HOTWIRE_B, v, false);
}

enum class TrkResult { None, Unproven, NotVehicle, Unreadable, Fixed, Busy, Sent };
// Sends the game's removal for the installed tracker (if any). Script thread.
TrkResult RemoveTracker(Handle v) {
  if (!Check(kTracker)) return TrkResult::Unproven;
  uint32_t mod = 0;
  bool removable = false, room = false;
  int kind;
  {
    Locked l;
    if (!l.held) return TrkResult::Unreadable;
    const uintptr_t e = VehEntity(v);
    if (!e) return TrkResult::NotVehicle;
    const uintptr_t c = ModComp(e);
    if (!c) return TrkResult::Unreadable;
    kind = FindTracker(c, mod, removable);
    if (kind > 0 && removable) room = PoolHasRoom(c);
  }
  if (kind == kTrkUnknown) return TrkResult::Unreadable;
  if (kind == kTrkNone) return TrkResult::None;
  if (!removable) return TrkResult::Fixed;
  if (!room) return TrkResult::Busy;
  native::Call(N::REMOVE_VEHICLE_MOD, v, mod);
  Log("veh.theft: tracker %08X removal sent", mod);
  return TrkResult::Sent;
}

int TrackerKind(Handle v) {
  if (!Check(kTracker)) return kTrkUnknown;
  Locked l;
  if (!l.held) return kTrkUnknown;
  const uintptr_t e = VehEntity(v);
  const uintptr_t c = e ? ModComp(e) : 0;
  if (!c) return kTrkUnknown;
  uint32_t mod; bool rem;
  return FindTracker(c, mod, rem);
}

// "Mark as yours" - runtime flags on this vehicle object only, NOT a save registration (that is the
// inventory route in namespace pv): not stolen (+0xE0 bit 3 off), owned by player (+0xE0 bit 1 on),
// can't be stolen (+0xE0 bit 2 on), unlocked, no hotwire, tracker stripped.
void Register(Handle v) {
  native::Call(N::SET_IS_STOLEN, v, false);
  native::Call(N::SET_OWNED_BY_PLAYER, v, true);
  native::Call(N::SET_CAN_BE_STOLEN, v, false);
  Unlock(v);
  const TrkResult r = RemoveTracker(v);
  Log("veh.theft: marked vehicle as yours for this session (stolen off, owned on, can't be stolen, unlocked, no hotwire; tracker %d) - not a save registration", (int)r);
}

void NotifyTrk(TrkResult r) {
  switch (r) {
    case TrkResult::None: ui::NotifyKey("veh.theft.msg.notrk"); break;
    case TrkResult::Fixed: ui::NotifyKey("veh.theft.msg.trkfixed"); break;
    case TrkResult::Busy: ui::NotifyKey("veh.theft.msg.trkbusy"); break;
    case TrkResult::Sent: ui::NotifyKey("veh.theft.msg.trksent"); break;
    default: ui::NotifyKey("common.failed"); break;
  }
}

// ---- camera + async aim ray (from movement.cpp) --------------------------------------------------
bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool CamRead(Vec3& pos, Vec3& fwd) {
  if (!Check(kAim)) return false;
  int32_t idx = -1;
  if (!mem::Read(E.camIdx, &idx, 4) || idx < 0 || idx > 1) return false;
  float m[8] = {};
  if (!mem::Read(E.camBase + (uintptr_t)idx * kViewportStride + kCamBack, m, sizeof m)) return false;
  Vec3 back{m[0], m[1], m[2]}, p{m[4], m[5], m[6]};
  if (!Finite(back) || !Finite(p)) return false;
  const float len = back.Len();
  if (len < 0.9f || len > 1.1f) return false;
  if (std::fabs(p.x) > 30000.f || std::fabs(p.y) > 30000.f || p.z < -1000.f || p.z > 10000.f) return false;
  pos = p;
  fwd = back * (-1.f / len);
  return true;
}

using AimDone = std::function<void(Handle veh)>;   // invalid handle = nothing aimed
struct Ray { int32_t probe; int ticks; AimDone done; Vec3 cam, fwd; float range; bool verbose; };
std::vector<Ray> g_rays;

// Vehicle closest to the camera's centre line, from the vehicle pool. A vehicle counts when its
// centre is in front of the camera, no farther than maxT along the line, and within
// 2.2 m + 4 degrees of the line (a car is ~2 m wide, 4-5 m long; its centre is what we have).
// Used when the ray misses (thin/far cars, glass, ray starting inside the car) or hits something
// that is not a vehicle (a driver, a wall right behind the car).
struct LinePick { Handle h; uintptr_t e = 0; float t = 0, off = 0; };
LinePick AlongLine(const Vec3& cam, const Vec3& fwd, float maxT) {
  LinePick best;
  if (!Check(kPool)) return best;
  const world::Snapshot s = world::Snap();
  Locked l;
  if (!l.held) return best;
  const uintptr_t mine = (s.valid && s.inVehicle) ? VehEntity(s.veh) : 0;
  float bestScore = 1e30f;
  const float tan4 = 0.0699f;
  ForEachVehicle([&](uintptr_t e) {
    if (e == mine || IsRail(e)) return;
    Vec3 p;
    if (!EntityPos(e, p)) return;
    const Vec3 d{p.x - cam.x, p.y - cam.y, p.z - cam.z};
    const float t = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
    if (t < 0.5f || t > maxT) return;
    const Vec3 perp{d.x - fwd.x * t, d.y - fwd.y * t, d.z - fwd.z * t};
    const float off = std::sqrt(perp.x * perp.x + perp.y * perp.y + perp.z * perp.z);
    if (off > 2.2f + t * tan4) return;
    const float score = off / (t + 2.f);   // smallest angle wins, close cars slightly favoured
    if (score >= bestScore) return;
    bestScore = score;
    best.e = e; best.t = t; best.off = off;
  });
  if (best.e) best.h = ToHandle(best.e);
  if (!best.h.Valid()) best = LinePick{};
  return best;
}

// Casts from the camera. The ray starts 2 m short of the player's depth (it ignores the player
// ped), so a car right beside you is not skipped and the ray never starts inside its body.
bool AimStart(float range, AimDone done, bool verbose = false) {
  Vec3 cam, fwd;
  if (!CamRead(cam, fwd)) { if (verbose) Log("veh.theft: aim - camera not readable"); return false; }
  // Player position from the entity (the snapshot's came back 0,0,0 in game, which made this skip
  // an arbitrary 0..10 m). Unknown or implausibly far from the camera: no skip.
  float skip = 0;
  Vec3 me;
  const char* src = "";
  bool havePos = false;
  {
    Locked l;
    havePos = l.held && PlayerPos(0, me, src);
  }
  if (havePos && (me - cam).Len() < 40.f)
    skip = std::clamp((me - cam).x * fwd.x + (me - cam).y * fwd.y + (me - cam).z * fwd.z - 2.f, 0.f, 10.f);
  const Vec3 a = cam + fwd * skip, b = cam + fwd * (skip + range);
  const int32_t probe = native::Call<int32_t>(N::SHAPETEST_START, Vec3{a.x, a.y, a.z}, Vec3{b.x, b.y, b.z},
                                              kRayFlags, world::PlayerPed(), kRayOptions);
  // A refused probe (0/-1, too many in flight) is kept as probe 0: the next poll uses the line pick alone.
  g_rays.push_back(Ray{(probe == 0 || probe == -1) ? 0 : probe, 0, std::move(done), cam, fwd, skip + range, verbose});
  return true;
}

void PollRays() {
  for (size_t i = 0; i < g_rays.size();) {
    alignas(16) Vec3 end, nrm;
    alignas(16) Handle hitEnt;
    int32_t hit = 0;
    const uint32_t st = g_rays[i].probe == 0 ? 3u
                        : native::Call<uint32_t>(N::SHAPETEST_RESULT, g_rays[i].probe, &hit, &end, &nrm, &hitEnt, false);
    if (st == 1 && ++g_rays[i].ticks < 90) { i++; continue; }
    Ray r = std::move(g_rays[i]);
    g_rays.erase(g_rays.begin() + i);
    Handle veh;
    const char* why = nullptr;
    float limit = r.range;
    if (st != 2) {
      why = st == 3 ? "shape test refused" : st == 1 ? "ray timed out" : "ray result lost";
    } else if (hit == 0) {
      why = "ray hit nothing";
    } else {
      const float dist = std::sqrt((end.x - r.cam.x) * (end.x - r.cam.x) + (end.y - r.cam.y) * (end.y - r.cam.y) +
                                   (end.z - r.cam.z) * (end.z - r.cam.z));
      if (hitEnt.Valid()) {
        Locked l;   // run the typed lookup under the native lock, as a native handler does
        if (l.held && VehEntity(hitEnt)) veh = hitEnt;
        else why = "ray hit an entity that is not a vehicle";
      } else {
        why = "ray hit the map";
      }
      // Something solid in the way: only accept vehicles up to just behind it.
      if (!veh.Valid() && std::isfinite(dist)) limit = std::min(limit, dist + 3.f);
    }
    if (!veh.Valid()) {
      const LinePick lp = AlongLine(r.cam, r.fwd, limit);
      if (lp.h.Valid()) {
        veh = lp.h;
        if (r.verbose)
          Log("veh.theft: aim - %s; picked vehicle %p on the centre line at %.0f m (%.1f m off)", why, (void*)lp.e, lp.t, lp.off);
      } else if (r.verbose) {
        Log("veh.theft: aim - %s; no vehicle near the centre line within %.0f m", why, limit);
      }
    }
    if (r.done) r.done(veh);
  }
}


// ---- nearby vehicles ------------------------------------------------------------------------------
struct Pick { Handle h; float dist = 0; uintptr_t e = 0; int lockBefore = -1, lockAfter = -1; };
// Closest vehicle to the player within maxDist. preferFront: vehicles behind the camera count 4x
// farther (reference 0x1804AA119). needSeat: a driver seat known to be taken is skipped; an
// unreadable seat is allowed but counts 2x farther (a known-free seat wins). Skips your vehicle
// and trains. Logs one line per search: player position + source, and why vehicles were rejected.
Pick Nearest(const char* what, float maxDist, bool preferFront, bool needSeat) {
  Pick best;
  if (!Check(kPool)) { Log("veh.theft: %s - vehicle pool route not proven", what); return best; }
  const world::Snapshot s = world::Snap();
  Vec3 cam, fwd;
  const bool haveFwd = preferFront && Check(kAim) && CamRead(cam, fwd);
  Locked l;
  if (!l.held) { Log("veh.theft: %s - native lock not taken", what); return best; }
  const uintptr_t mine = (s.valid && s.inVehicle) ? VehEntity(s.veh) : 0;
  Vec3 me;
  const char* src = "";
  if (!PlayerPos(mine, me, src)) {
    Log("veh.theft: %s - player position unknown: %s (snapshot %.1f, %.1f, %.1f)", what, src, s.pos.x, s.pos.y, s.pos.z);
    return best;
  }
  struct { int live = 0, own = 0, rail = 0, nopos = 0, beyond = 0, taken = 0, unknownSeat = 0; float closest = -1; } n;
  float bestScore = 1e30f;
  const bool poolOk = ForEachVehicle([&](uintptr_t e) {
    n.live++;
    if (e == mine) { n.own++; return; }
    if (IsRail(e)) { n.rail++; return; }
    Vec3 p;
    if (!EntityPos(e, p)) { n.nopos++; return; }
    const Vec3 d{p.x - me.x, p.y - me.y, p.z - me.z};
    const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
    const float dist = std::sqrt(d2);
    if (n.closest < 0 || dist < n.closest) n.closest = dist;
    if (d2 > maxDist * maxDist) { n.beyond++; return; }
    float score = d2;
    if (haveFwd && d.x * fwd.x + d.y * fwd.y < 0) score *= 4.f;
    if (score >= bestScore) return;
    if (needSeat) {
      const Seat st = DriverSeat(e);
      if (st == Seat::Taken) { n.taken++; return; }
      if (st == Seat::Unknown) {
        n.unknownSeat++;
        score *= 2.f;
        if (score >= bestScore) return;
      }
    }
    bestScore = score;
    best.e = e;
    best.dist = dist;
  });
  Handle h;
  if (best.e) h = ToHandle(best.e);
  if (best.e) best.lockBefore = LockValue(best.e);
  Log("veh.theft: %s - player at (%.1f, %.1f, %.1f) from %s%s; pool %s, %d live vehicle(s): %d yours, %d train(s), "
      "%d without position, %d beyond %.0f m, %d with driver, %d seat unknown; closest %.1f m -> %s %p at %.1f m%s",
      what, me.x, me.y, me.z, src, IsZero(s.pos) ? " (coords native gave 0,0,0)" : "", poolOk ? "ok" : "REJECTED",
      n.live, n.own, n.rail, n.nopos, n.beyond, maxDist, n.taken, n.unknownSeat, n.closest,
      best.e ? "picked" : "none", (void*)best.e, best.dist, best.e && !h.Valid() ? " (handle conversion FAILED)" : "");
  best.h = h;
  if (!best.h.Valid()) best = Pick{};
  return best;
}

void LockDoors(Handle v) { native::Call(N::SET_DOORS_LOCKED, v, kLockLocked); }

// Door-lock value behind a handle (-1 unknown). Script thread.
int LockValueOf(Handle v) {
  if (!ProveLockValue()) return -1;
  Locked l;
  return l.held ? LockValue(VehEntity(v)) : -1;
}
// Unlock + log the game's door-lock value before and after (diagnosis for "still breaks in").
void UnlockLogged(Handle v, const char* what) {
  const int before = LockValueOf(v);
  Unlock(v);
  Log("veh.theft: %s - door-lock value %d -> %d", what, before, LockValueOf(v));
}

// On foot, every 250 ms: vehicles within 8 m of the player get unlocked (doors value 1) and lose the
// hotwire flags. A vehicle is re-sent as soon as its door-lock value is anything but 1 (at most
// once a second), and every 5 s anyway to keep the hotwire flags cleared.
// The old version measured from the snapshot position, which was 0,0,0 in game: it unlocked
// vehicles near the map origin, never the one in front of you.
struct BreakSeen { uint32_t id; uint64_t sent, first; int sends; bool warned; };
std::vector<BreakSeen> g_break;
uint64_t g_breakNoPosLog = 0;
void BreakInTick(uint64_t now) {
  if (!Check(kPool)) return;
  const bool lockRead = ProveLockValue();
  g_break.erase(std::remove_if(g_break.begin(), g_break.end(), [&](const BreakSeen& x) { return now - x.sent > 30000; }),
                g_break.end());
  struct Todo { uint32_t id; Handle h; uintptr_t e; int before; float dist; };
  std::vector<Todo> todo;
  {
    Locked l;
    if (!l.held) return;
    Vec3 me;
    const char* src = "";
    if (!PlayerPos(0, me, src)) {
      if (now >= g_breakNoPosLog) { g_breakNoPosLog = now + 10000; Log("veh.theft: break-in - player position unknown: %s", src); }
      return;
    }
    ForEachVehicle([&](uintptr_t e) {
      if (todo.size() >= 8) return;
      Vec3 p;
      if (!EntityPos(e, p)) return;
      const float dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z;
      const float d2 = dx * dx + dy * dy + dz * dz;
      if (d2 > 64.f) return;
      const uint32_t id = ent::Id(e);
      const int lock = lockRead ? LockValue(e) : -1;
      uint64_t since = ~0ull;
      for (auto& b : g_break) if (b.id == id) { since = now - b.sent; break; }
      const bool need = (lock != 1 && since >= 1000) || since >= 5000;
      if (!need) return;
      const Handle h = ToHandle(e);
      if (h.Valid()) todo.push_back({id, h, e, lock, std::sqrt(d2)});
    });
  }
  for (auto& t : todo) {
    Unlock(t.h);
    int after = -1;
    if (lockRead) {
      Locked l;
      if (l.held && VehEntity(t.h) == t.e) after = LockValue(t.e);
    }
    BreakSeen* b = nullptr;
    for (auto& x : g_break) if (x.id == t.id) { b = &x; break; }
    if (!b) {
      g_break.push_back({t.id, now, now, 1, false});
      Log("veh.theft: break-in - unlocked vehicle %p at %.1f m (door-lock value %d -> %d)", (void*)t.e, t.dist, t.before, after);
      continue;
    }
    b->sent = now;
    b->sends++;
    // Value back to "locked" within seconds of our unlock: something re-locks it every time.
    if (t.before != 1 && t.before >= 0 && !b->warned && b->sends >= 4 && now - b->first < 15000) {
      b->warned = true;
      Log("veh.theft: break-in - vehicle %p keeps going back to door-lock value %d (re-locked by the game/script)",
          (void*)t.e, t.before);
    }
  }
}

// ---- police look (showroom presets, table from the reference 0x180A3F250, joaat names) -------------
struct PolicePreset { uint32_t preset, model; const char* name; };
const PolicePreset kPolicePresets[] = {
    {0xDE904E9F, 0xFDAEBF27, "Aleutian - Police Main"},
    {0x6B6CA5BA, 0xD09E6BCD, "Ambulance2 - Police Main"},
    {0xBDE48678, 0x17B17BF8, "Bison1800 - Police Ambrosia"},
    {0xAD999192, 0x17B17BF8, "Bison1800 - Police Kellycounty"},
    {0x24A8876C, 0x17B17BF8, "Bison1800 - Police Leonardcounty"},
    {0x71619B0E, 0x17B17BF8, "Bison1800 - Police Lummoxcounty"},
    {0x5CEEA4DA, 0x17B17BF8, "Bison1800 - Police Lummoxcounty 5 Star"},
    {0x4AAD0E75, 0x17B17BF8, "Bison1800 - Police Main"},
    {0xFB08E0CB, 0x17B17BF8, "Bison1800 - Police Marianacounty"},
    {0x62CE64A3, 0x17B17BF8, "Bison1800 - Police Marianacounty 1 Star"},
    {0xD369A151, 0x17B17BF8, "Bison1800 - Police Marianacounty 3 Star"},
    {0x630E0CB1, 0x17B17BF8, "Bison1800 - Police Marianacounty 4 Star"},
    {0x3B58CEE0, 0x17B17BF8, "Bison1800 - Police Marianacounty 5 Star"},
    {0x88DD615E, 0x17B17BF8, "Bison1800 - Police Nationalcoastguard"},
    {0x6F7CAFF5, 0x17B17BF8, "Bison1800 - Police Portgellhorn"},
    {0x7FD0E12A, 0x17B17BF8, "Bison1800 - Police Vicebeach"},
    {0x376B4D57, 0x17B17BF8, "Bison1800 - Police Vicedale"},
    {0x95771544, 0x17B17BF8, "Bison1800 - Spec Level Police"},
    {0x18D9BBB5, 0xAB092C04, "Bison900 - Police Main"},
    {0xFA9941F2, 0xAB092C04, "Bison900 - Police Watsonbay"},
    {0xC4793C01, 0xAB092C04, "Bison900 - Police Watsonbay 3 Star"},
    {0xCF26191C, 0xAB092C04, "Bison900 - Spec Level Police"},
    {0xFC7F88A2, 0x194C4397, "Blast - Police Leonardcounty"},
    {0x30707A0C, 0x194C4397, "Blast - Police Main"},
    {0x982EFA22, 0x194C4397, "Blast - Police Portgellhorn"},
    {0xA7551941, 0x194C4397, "Blast - Police Vicebeach"},
    {0x74F7BED2, 0x194C4397, "Blast - Police Watsonbay"},
    {0x582E4B69, 0xEDD516C6, "Buffalo - Police Main"},
    {0x84F29776, 0x36F2D2CF, "Buffalo6 - Police #1"},
    {0x78F4A6F5, 0x36F2D2CF, "Buffalo6 - Police Belville"},
    {0x40D1880A, 0x36F2D2CF, "Buffalo6 - Police Capripolice"},
    {0x5FAD40A4, 0x36F2D2CF, "Buffalo6 - Police Highwaypatrol"},
    {0x05CDB469, 0x36F2D2CF, "Buffalo6 - Police Main"},
    {0x31354F0C, 0x36F2D2CF, "Buffalo6 - Police Vicebeach"},
    {0x0D9064C6, 0x36F2D2CF, "Buffalo6 - Police Vicecity"},
    {0x5C4FA0BC, 0x36F2D2CF, "Buffalo6 - Police Vicecity 1 Star"},
    {0xD5DA5242, 0x36F2D2CF, "Buffalo6 - Police Vicecity 2 Star"},
    {0x2CB0A101, 0x36F2D2CF, "Buffalo6 - Police Vicecity 3 Star"},
    {0x5AE0A854, 0x36F2D2CF, "Buffalo6 - Police Vicecity 4 Star"},
    {0x528482BB, 0x36F2D2CF, "Buffalo6 - Police Vicedale"},
    {0x7D738BE9, 0x36F2D2CF, "Buffalo6 - Police Vicedale 1 Star"},
    {0x16156646, 0x36F2D2CF, "Buffalo6 - Police Vicedale 2 Star"},
    {0xB2E65897, 0x36F2D2CF, "Buffalo6 - Police Vicedale 3 Star"},
    {0x5D32990C, 0x36F2D2CF, "Buffalo6 - Police Waning Sands"},
    {0xDB95E57A, 0xAFBB2CA4, "Burrito - Police Ambrosia"},
    {0x55328FE0, 0xAFBB2CA4, "Burrito - Police Belville"},
    {0x6A7A057F, 0xAFBB2CA4, "Burrito - Police Main"},
    {0x12A42479, 0x2F03547B, "Buzzard - Police Kellycounty"},
    {0xBB7B509B, 0x2F03547B, "Buzzard - Police Leonardcounty"},
    {0x99BA3536, 0x2F03547B, "Buzzard - Police Lummoxcounty"},
    {0x107BF97C, 0x2F03547B, "Buzzard - Police Main"},
    {0xE8A0E8AD, 0x2F03547B, "Buzzard - Police Marianacounty"},
    {0xA9FBC950, 0x2F03547B, "Buzzard - Police VCPD"},
    {0x7EC7811E, 0x2F03547B, "Buzzard - Police Vicedale"},
    {0xC5F87A7B, 0xF0E46AEE, "Coastguard - Police Main"},
    {0xF37D84A5, 0xF0E46AEE, "Coastguard - Police Vicedale"},
    {0x80640379, 0x98F65A5E, "Coquette4 - Police Main"},
    {0x829DF565, 0x734C5E50, "Gauntlet4 - Police #1"},
    {0xA55EADB3, 0x734C5E50, "Gauntlet4 - Police Capri 1 Star"},
    {0x087D0BC4, 0x734C5E50, "Gauntlet4 - Police Highwaypatrol #0"},
    {0x47E3E3C3, 0x734C5E50, "Gauntlet4 - Police Main"},
    {0x01C36064, 0x734C5E50, "Gauntlet4 - Police Unmarked"},
    {0xDD54A812, 0x734C5E50, "Gauntlet4 - Police Vicebeach 1 Star"},
    {0xFB7976E3, 0x9628879C, "Granger - Police Hamlet"},
    {0xAB484F95, 0x9628879C, "Granger - Police Lummoxcounty"},
    {0x9BD67193, 0x9628879C, "Granger - Police Lummoxcountyk9"},
    {0x67DB2FCB, 0x9628879C, "Granger - Police Main"},
    {0xB178016A, 0x9628879C, "Granger - Police Marianacounty"},
    {0x447DFA18, 0x9628879C, "Granger - Police Marianacounty 4 Star"},
    {0x2C55EE84, 0x9628879C, "Granger - Police Vicedale"},
    {0xFDB6244B, 0xCE0B9F22, "Landstalker2 - Police Belville 1 Star"},
    {0xD5768BB8, 0xCE0B9F22, "Landstalker2 - Police Capri"},
    {0xE8DDAAC0, 0xCE0B9F22, "Landstalker2 - Police Main"},
    {0x901599B1, 0xCE0B9F22, "Landstalker2 - Police Vicedale"},
    {0xEE17625E, 0xCE0B9F22, "Landstalker2 - Police Vicedale 4 Star"},
    {0xA8CE1EF9, 0x57A536C6, "Lowline - Police #1"},
    {0x1ABF157E, 0x57A536C6, "Lowline - Police Ambrosia"},
    {0xC667FF1B, 0x57A536C6, "Lowline - Police Keylento"},
    {0x7D2FB43C, 0x57A536C6, "Lowline - Police Leonardcounty"},
    {0xAC795F4D, 0x57A536C6, "Lowline - Police Main"},
    {0xC60CDF93, 0x57A536C6, "Lowline - Police Marianacounty"},
    {0x30CEA199, 0x57A536C6, "Lowline - Police Marianacounty 3 Star"},
    {0xFEA5467F, 0x57A536C6, "Lowline - Police VCPD"},
    {0xAA66EC2F, 0x57A536C6, "Lowline - Police VCPD 1 Star"},
    {0x39EBBB37, 0x57A536C6, "Lowline - Police VCPD 2 Star"},
    {0xDF23DA7B, 0x57A536C6, "Lowline - Police VCPD 3 Star"},
    {0x8A931027, 0x57A536C6, "Lowline - Police VCPD 4 Star"},
    {0x8FAD92A8, 0x57A536C6, "Lowline - Police Vicecity #0"},
    {0xAA183385, 0x57A536C6, "Lowline - Police Vicedale #0"},
    {0xB4497A43, 0x8332A49A, "Lurepredator - Police Ambrosia"},
    {0xFB1C38ED, 0x8332A49A, "Lurepredator - Police Main"},
    {0x40D23C85, 0x8332A49A, "Lurepredator - Police Marianacounty"},
    {0x13933A9D, 0x8332A49A, "Lurepredator - Police Portgellhorn"},
    {0x45F526BB, 0x8332A49A, "Lurepredator - Police VCPD"},
    {0xC41C45D4, 0x8332A49A, "Lurepredator - Police Vicedale"},
    {0xF3BF3F19, 0x8332A49A, "Lurepredator - Police Watsonbay"},
    {0xC638F897, 0xE1B7C320, "Montagne - Police Highwaypatrol"},
    {0xF069CE1D, 0xE1B7C320, "Montagne - Police Kellycounty"},
    {0x7427D52A, 0xE1B7C320, "Montagne - Police Kellycounty 4 Star"},
    {0x099C31D3, 0xE1B7C320, "Montagne - Police Keylento"},
    {0xC79182C9, 0xE1B7C320, "Montagne - Police Leonardcounty"},
    {0x9C9F68DE, 0xE1B7C320, "Montagne - Police Leonardcounty #0"},
    {0x2A9B24D0, 0xE1B7C320, "Montagne - Police Leonardcounty 4 Star"},
    {0x1B2691DA, 0xE1B7C320, "Montagne - Police Main"},
    {0xEC4E8345, 0xE1B7C320, "Montagne - Police Nationalcoastguard"},
    {0x38332F67, 0xE1B7C320, "Montagne - Police Spec #0"},
    {0x77CBF166, 0xE1B7C320, "Montagne - Police VCPD"},
    {0xE97269EE, 0xE1B7C320, "Montagne - Police VCPD 1 Star"},
    {0x755E95CD, 0xE1B7C320, "Montagne - Police Vicedale"},
    {0xC427E060, 0xD80F4A44, "Patriot3 - Police Main"},
    {0xF3195068, 0xD80F4A44, "Patriot3 - Police Noose"},
    {0x14938D8F, 0xD80F4A44, "Patriot3 - Police Turret"},
    {0xEE3FA2FB, 0x1517D4D9, "Polmav - Police Leonardcounty"},
    {0xF69E22B7, 0x1517D4D9, "Polmav - Police Main"},
    {0xCADCEB34, 0x1517D4D9, "Polmav - Police Marianacounty"},
    {0x759F20E5, 0x1517D4D9, "Polmav - Police Noose"},
    {0x8ABD55D7, 0x1517D4D9, "Polmav - Police Vicedale"},
    {0x94FEEA1D, 0xF219AF13, "Rhode - Police Kellycounty"},
    {0x4DDA07E9, 0xF219AF13, "Rhode - Police Keylento"},
    {0x1F4A6E44, 0xF219AF13, "Rhode - Police Main"},
    {0xA69B503F, 0xF219AF13, "Rhode - Police Nationalcoastguard"},
    {0xEAE559B1, 0xF219AF13, "Rhode - Police Vicebeach"},
    {0x74E5FB8F, 0xB822A1AA, "Riot - Police Capri"},
    {0xDD0E31CF, 0xB822A1AA, "Riot - Police Main"},
    {0xEE51438B, 0xB822A1AA, "Riot - Police Vicedale"},
    {0x65302863, 0xF4E1AA15, "Scorcher - Police Capri"},
    {0x7DFDE797, 0xF4E1AA15, "Scorcher - Police Main"},
    {0x39FE5F38, 0xF4E1AA15, "Scorcher - Police Vicebeach"},
    {0x9E9D8448, 0x928C8BBC, "Skivvy - Police Main"},
    {0xDC81C23F, 0x0AAA8B43, "Sovereign107 - Police Capripolice 1 Star"},
    {0x6324EF5E, 0x0AAA8B43, "Sovereign107 - Police Main"},
    {0x2FC1BA27, 0x0AAA8B43, "Sovereign107 - Police VCPD"},
    {0x6DFCDD58, 0x0AAA8B43, "Sovereign107 - Police Vicebeach"},
    {0x69EA6FF3, 0x0AAA8B43, "Sovereign107 - Police Vicedale"},
    {0xB69D6346, 0x33F2DEA5, "Stanierg2 - Police Hamlet"},
    {0xB246C150, 0x33F2DEA5, "Stanierg2 - Police Hamlet 3 Star"},
    {0x2CA274DE, 0x33F2DEA5, "Stanierg2 - Police Ie Cop Patdown #1"},
    {0x7F8AE636, 0x33F2DEA5, "Stanierg2 - Police Leonardcounty #1"},
    {0xB2D70B42, 0x33F2DEA5, "Stanierg2 - Police Leonardcounty 3 Star"},
    {0x7EB5A4FD, 0x33F2DEA5, "Stanierg2 - Police Lummoxcounty"},
    {0xA1EF033E, 0x33F2DEA5, "Stanierg2 - Police Main"},
    {0xF18CEBE6, 0x33F2DEA5, "Stanierg2 - Police Portgellhorn"},
    {0x9E27CABF, 0x33F2DEA5, "Stanierg2 - Police VCPD"},
    {0x6173E1B9, 0x33F2DEA5, "Stanierg2 - Police VCPD 1 Star"},
    {0xE7FC6596, 0x33F2DEA5, "Stanierg2 - Police VCPD 2 Star"},
    {0xB4246865, 0x33F2DEA5, "Stanierg2 - Police VCPD 3 Star"},
    {0x2E9C45D5, 0x33F2DEA5, "Stanierg2 - Police VCPD 4 Star"},
    {0x245E67B5, 0x6827CF72, "Stockade - Police Kellycounty"},
    {0x889E8547, 0x6827CF72, "Stockade - Police Main"},
    {0x8CE0948B, 0x6827CF72, "Stockade - Police Vicedale"},
    {0x406D4450, 0x1044926F, "Tempesta - Police Main"},
    {0x352C5F97, 0x3D8BFBDC, "Trailerbox - Police Ambrosia"},
    {0x31E4AEB5, 0x3D8BFBDC, "Trailerbox - Police Main"},
    {0xEBEF22C1, 0xA09E15FD, "Valkyrie - Police Kellycounty"},
    {0x358FA973, 0xA09E15FD, "Valkyrie - Police Main"},
    {0x48AB0364, 0xA09E15FD, "Valkyrie - Police Noose"},
    {0xAA7D7012, 0xA09E15FD, "Valkyrie - Police Vicedale"},
    {0x0C0FA39A, 0x11CBC051, "Verus - Police Main"},
    {0x3A5504F5, 0x11CBC051, "Verus - Police Vicebeach"},
};
// Models the reference refuses to modify (0x1804A79A1).
constexpr uint32_t kNoModModels[] = {0x4C3FFF49, 0x070DA056, 0x2BD3B846, 0x457926D1, 0x59B35F0C, 0xFE6D9E0B};
std::unordered_map<uint32_t, size_t> g_policeNext;   // script thread: model -> next table index

void PoliceConvert() {
  const Handle v = world::PlayerVehicle();
  if (!v.Valid()) { ui::NotifyKey("veh.theft.msg.need"); return; }
  if (!Check(kPolice)) { ui::NotifyKey("common.unavailable"); return; }
  uint32_t model = 0;
  bool ready = false, isVeh = false;
  {
    Locked l;
    if (!l.held) { ui::NotifyKey("common.failed"); return; }
    const uintptr_t e = VehEntity(v);
    isVeh = e != 0;
    if (e) {
      model = ModelOf(e);
      ready = ent::Component(e, 0x1E) && ent::RdPtr(game::Rva(kRvaPresetA)) && ent::RdPtr(game::Rva(kRvaPresetB)) &&
              ent::RdPtr(game::Rva(kRvaModCatalog));
    }
  }
  if (!isVeh) { ui::NotifyKey("common.failed"); return; }
  for (uint32_t m : kNoModModels)
    if (m == model) { ui::NotifyKey("veh.theft.msg.nomods"); return; }
  std::vector<size_t> idx;
  for (size_t i = 0; i < std::size(kPolicePresets); ++i)
    if (kPolicePresets[i].model == model) idx.push_back(i);
  if (idx.empty()) {
    // No police look for this model: lights and siren only, like the reference's fallback.
    native::Call(N::SET_SIREN, v, true);
    native::Call(N::SET_SIREN_EXTRA, v, true);
    Log("veh.theft: police convert - no preset for model %08X, siren only", model);
    ui::NotifyKey("veh.theft.msg.nopolice");
    return;
  }
  if (!ready) { Log("veh.theft: police convert - preset data not ready"); ui::NotifyKey("common.failed"); return; }
  size_t pick = 0;
  auto it = g_policeNext.find(model);
  if (it == g_policeNext.end()) {
    for (size_t k = 0; k < idx.size(); ++k)
      if (std::strstr(kPolicePresets[idx[k]].name, "Police Main")) { pick = k; break; }
  } else {
    pick = it->second % idx.size();
  }
  g_policeNext[model] = pick + 1;
  const PolicePreset& pp = kPolicePresets[idx[pick]];
  native::Call(N::APPLY_PRESET, v, pp.preset);
  native::Call(N::SET_SIREN, v, true);
  native::Call(N::SET_SIREN_EXTRA, v, true);
  Log("veh.theft: police convert - preset %08X (%s) on model %08X, %zu/%zu", pp.preset, pp.name, model, pick + 1, idx.size());
  ui::NotifyKey("veh.theft.msg.police", pp.name, (int)(pick + 1), (int)idx.size());
}

// ---- settings and tick state ----------------------------------------------------------------------
bool g_autoAim = false, g_autoReg = false, g_autoTrk = false, g_breakIn = false;
uint64_t g_nextBreak = 0, g_nextNear = 0;
std::atomic<int> g_trkShown{-2};   // -2 not in a vehicle, else Trk value

struct Current {
  Handle veh;
  bool registered = false;
  int trkTries = 0;
  bool trkSent = false;
  uint64_t trkNext = 0, infoNext = 0;
} C;
Handle g_lastAimed;
uint64_t g_lastAimedT = 0, g_nextAim = 0;
bool g_aimPending = false;

namespace pv { void SaveTick(uint64_t now); }
void Tick() {
  PollRays();
  const world::Snapshot s = world::Snap();
  const uint64_t now = NowMs();
  const Handle v = (s.valid && s.inVehicle) ? s.veh : Handle{};
  if (v != C.veh) C = Current{v};

  if (v.Valid()) {
    if (g_autoReg && !C.registered && Check(kRegister)) {
      native::Call(N::SET_IS_STOLEN, v, false);
      native::Call(N::SET_OWNED_BY_PLAYER, v, true);
      native::Call(N::SET_CAN_BE_STOLEN, v, false);
      Unlock(v);
      C.registered = true;
    }
    // Tracker: sent, then re-checked 1.5 s later; at most 3 tries per vehicle.
    if ((g_autoTrk || g_autoReg) && C.trkTries < 3 && now >= C.trkNext && Check(kTracker)) {
      const TrkResult r = RemoveTracker(v);
      if (r == TrkResult::None && C.trkSent) ui::NotifyKey("veh.theft.msg.trkgone");
      if (r == TrkResult::Sent) C.trkSent = true;
      C.trkTries = (r == TrkResult::Sent || r == TrkResult::Busy) ? C.trkTries + 1 : 3;
      C.trkNext = now + 1500;
    }
    if (now >= C.infoNext) {
      C.infoNext = now + 1000;
      g_trkShown = TrackerKind(v);
    }
  } else {
    g_trkShown = -2;
  }

  if (g_breakIn && !v.Valid() && now >= g_nextBreak) {
    g_nextBreak = now + 250;
    BreakInTick(now);
  }

  // Unlock while aiming (on foot): one ray at a time, every 250 ms.
  if (g_autoAim && !v.Valid() && !g_aimPending && now >= g_nextAim && Check(kAim)) {
    g_nextAim = now + 250;
    g_aimPending = AimStart(30.f, [](Handle veh) {
      g_aimPending = false;
      if (!veh.Valid()) return;
      const uint64_t t = NowMs();
      if (veh == g_lastAimed && t - g_lastAimedT < 5000) return;
      Unlock(veh);
      if (veh != g_lastAimed) ui::NotifyKey("veh.theft.msg.unlocked");
      g_lastAimed = veh;
      g_lastAimedT = t;
    });
  }
  pv::SaveTick(now);
}

void WithAimed(std::function<void(Handle)> fn) {
  script::Run([fn = std::move(fn)] {
    if (!AimStart(80.f, [fn](Handle veh) {
          if (!veh.Valid()) { ui::NotifyKey("veh.theft.msg.noaim"); return; }
          fn(veh);
        }, true))
      ui::NotifyKey("veh.theft.msg.nocam");
  });
}

std::string TrkText() {
  switch (g_trkShown.load()) {
    case -2: return i18n::T("veh.theft.trk.o.out");
    case kTrkNone: return i18n::T("veh.theft.trk.o.none");
    case kTrkStd: return i18n::T("veh.theft.trk.o.std");
    case kTrkAdv: return i18n::T("veh.theft.trk.o.adv");
    case kTrkMil: return i18n::T("veh.theft.trk.o.mil");
    case kTrkInt: return i18n::T("veh.theft.trk.o.int");
    default: return i18n::T("veh.theft.trk.o.unk");
  }
}

// Nearby actions: at most one per second (like the reference).
bool NearCooldown() {
  const uint64_t now = NowMs();
  if (now < g_nextNear) { ui::NotifyKey("veh.theft.msg.wait"); return false; }
  g_nextNear = now + 1000;
  return true;
}

void EnterVehicle(Handle v) {
  Unlock(v);
  world::PutPedInVehicle(world::PlayerPed(), v, -1);
}

// Greyed (with "unavailable") until the game is up and the route is proven, like movement.cpp.
std::function<bool()> Avail(Proof p, Proof q = kUnlock) {
  return [p, q] { return game::Ready() && Check(p) && Check(q); };
}
// ==== Primary personal vehicle and impound (EXPERIMENTAL, writes the save) =====================
// Own copies of the inventory steps money.cpp proves (docs/features/money.md, docs/features/vehicle_theft.md):
//   give entry 0x11FC930 -> core 0x2EC47E0: alloc 0x2EC2410, request 0x2EBA520, add 0x15A4F20,
//   destroy 0xBFE920, commit 0xDAABA0 (call sites inside the core are checked);
//   removal core 0x2EC18F0: removal-op add 0x5B66D00 (site +0x50C), op vtable 0x66E4B30 (+0x480).
namespace pv {
constexpr uint32_t kReasonGive = 0x694CF143, kReasonTake = 0x518E5C1C, kTakeMode = 0xB0117842;
constexpr uint8_t kTakeFlags = 0x22;
constexpr uint32_t kCash = 0x7C407083, kDebtItem = 0x04744B07;
constexpr uint32_t kNullStatus = 0xAB3CD80, kNullId = 0xABB6900;
constexpr uint32_t kGive = 0x11FC930, kCore = 0x2EC47E0, kTakeCore = 0x2EC18F0, kTakeOpVtbl = 0x66E4B30;
constexpr uint32_t kRegistry = 0xABB75A0, kPriceRoot = 0xABB9AA8, kNameMap = 0x99FED10;
constexpr uint32_t kExtraVtbl = 0x655D0B0;        // vtable of the slot-property block the request takes
constexpr uint32_t kPvContainer = 0x9D966C16, kSpecType = 0xDD245B9C, kExtraKey = 0x437C95CC;
constexpr uint32_t kJason = 0x072B3FF4, kLucia = 0xD058819F, kLuciaModel = 0xE472B687;
constexpr uint32_t kSlotJason = 0x1142580E, kSlotLucia = 0x2255FA35;
constexpr uint32_t kImpoundA = 0x7BCB4ABA, kImpoundB = 0x3D306C43, kReclaimBox = 0xD74179C5;
constexpr uint64_t LINK = 0x9B10D2F10DC7C11E;     // (u32 owner, Handle veh, u8* itemId16)
constexpr uint64_t EQUIP = 0x7AD89F2F8CBCEE1D;    // (u32 owner, u8* itemId16, bool, u32 reason) -> int

constexpr const char* kGiveProof = "4D 85 C9 0F 8F A7 7E CC 01 8B 05 41 04 94 09 89 02 C3";
constexpr const char* kCoreProof =
    "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 48 03 00 00 4C 8B AC 24 B8 03 00 00 8B AC 24 B0 03 "
    "00 00 44 89 C3 4D 89 CF 48 89 D6 45 31 C9 48 89 CF 45 8A 45 00 89 EA E8 F4 DB FF FF 48 89 44 24 "
    "58 48 85 C0 0F 84 0F 01 00 00 4C 8D 64 24 70 49 89 C6 48 8D 84 24 80 00 00 00 C5 F8 57 C0 48 89 "
    "F9 89 DA 4D 89 F8 48 89 74 24 50 4D 89 E1 48 89 40 F8 48 C7 40 F0 04 00 00 00 C5 F8 11 44 24 20 "
    "E8 0B 44 A3 FD 41 8B 4C 24 04 85 C9 0F 95 C2 20 C2 80 FA 01 0F 85 A1 00 00 00 45 31 E4 4C 8D BC "
    "24 60 01 00 00 31 F6 4C 8B 4C 24 78 43 8B 44 21 30 85 C0 74 74 4B 83 3C 21 00 74 6D 4B 83 7C 21 "
    "08 00 74 65 4F 8B 44 21 20 4D 85 C0 7E 5B C5 F8 28 05 4A 20 CF 07 48 8D 4C 24 60 4D 01 E1 89 DA "
    "89 6C 24 30 89 44 24 20 C6 44 24 48 01 48 C7 44 24 40 00 00 00 00 C6 44 24 28 00 48 89 4C 24 38 "
    "4C 89 F9 C5 F8 29 44 24 60 E8 32 5C FF FF 45 8A 45 00 4C 89 F1 4C 89 FA E8 23 06 6E FE 4C 89 F9 "
    "E8 1B A0 D3 FD 8B 4C 24 74 48 FF C6 89 C8 49 83 C4 38 48 39 C6 0F 82 6C FF FF FF 41 83 BE 6C 01 "
    "00 00 00 74 1E 48 8B 54 24 50 4C 8D 44 24 58 48 89 F9 E8 69 62 EE FD EB 25 8B 05 41 84 C7 07 89 "
    "06 EB 35 49 8B 06 4C 89 F1 BA 01 00 00 00 FF 50 18 8B 05 29 84 C7 07 48 8B 4C 24 50 89 01 C7 44 "
    "24 74 00 00 00 00 48 8D 84 24 80 00 00 00 48 8B 4C 24 78 48 39 C8 75 14 48 81 C4 48 03 00 00 5B "
    "5D 5F 5E 41 5C 41 5D 41 5E 41 5F C3 48 85 C9 74 E7 E8 9A 77 ED 01 EB E0";
constexpr const char* kTakeCoreProof = "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 78 01 00 00 48 83 3D";
constexpr const char* kTxAddProof = "E9 8B BC 21 FC CC";
// LINK / EQUIP handlers (lock lea/call wildcarded): argument reads as listed above.
constexpr const char* kLinkProof =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "48 8D 54 24 20 C5 F8 10 40 08 4C 8B 40 18 C5 F8 29 02 8B 08 E8";
constexpr const char* kEquipProof =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 "
    "83 78 10 00 44 8B 48 18 48 8B 50 08 8B 08 41 0F 95 C0 E8 ?? ?? ?? ?? 48 8B 4E 08 48 98 48 89 01";
struct Piece { const char* name; uint32_t rva; uint32_t site; const char* proof; };
const Piece kPieces[] = {
    {"theft.inv.alloc", 0x2EC2410, 0x37, "48 83 EC 28 89 D0 48 8D 54 24 27 44 88 02 41 89 C0 E8"},
    {"theft.inv.request", 0x2EBA520, 0x109, "41 57 41 56 56 57 55 53 48 81 EC 48 01 00 00 44 8B 94 24 B0 01 00 00"},
    {"theft.inv.add", 0x15A4F20, 0x118, "41 56 56 57 53 48 81 EC 18 02 00 00 48 8D 5C 24 30 48 89 CE"},
    {"theft.inv.destroy", 0xBFE920, 0x120, "41 57 41 56 56 57 53 48 83 EC 20 48 8D 05 ?? ?? ?? ?? 48 89 CE 48 89 01"},
    {"theft.inv.commit", 0xDAABA0, 0x152, "56 57 53 48 83 EC 20 48 89 D6 49 8B 10 48 8D 1D"},
};
enum { kAlloc, kRequest, kAdd, kDestroy, kCommit, kPieceCount };
uintptr_t g_fn[kPieceCount] = {};
uintptr_t g_take = 0, g_txAdd = 0;

// Item hashes the reference refuses to touch (sorted; some vehicle items, some fees).
const uint32_t kBlocked[] = {
    0x00875C50, 0x01BAD7D5, 0x02D135CB, 0x032EE7FD, 0x047798FC, 0x051361F0, 0x0574A516, 0x058D22F6,
    0x05BBF12E, 0x06CE9B27, 0x08B64701, 0x090CCD62, 0x09B1F481, 0x0AA403FF, 0x0AC2B503, 0x0B505823,
    0x0BFAB262, 0x0C7ED785, 0x0E566BDA, 0x0EB4140C, 0x0F4A84D6, 0x0FB30FE7, 0x1080942B, 0x1139BFBD,
    0x11873F77, 0x142A2366, 0x1449AEF2, 0x14FA3A01, 0x1650852D, 0x166CC942, 0x1875CDFB, 0x18A6B84D,
    0x19DF6E2D, 0x1A63FCE2, 0x1B90C4AB, 0x1BCDE244, 0x1BF9D808, 0x1CC92FFB, 0x1D013211, 0x1D164075,
    0x1D5039BB, 0x1D9401F9, 0x1DB2E362, 0x1F268495, 0x1F3C29C6, 0x1FE5044E, 0x20836C15, 0x20A0DECA,
    0x21476931, 0x2158AA6E, 0x219574E1, 0x21B4C86B, 0x21F60984, 0x222545BD, 0x23E8368B, 0x245634F2,
    0x2468B0C7, 0x24988D7D, 0x24CC56B0, 0x25F58E12, 0x26FBDECD, 0x282511CC, 0x28318D32, 0x285679DB,
    0x2B2A5E7A, 0x2B57BBA7, 0x2BC06506, 0x2C868A97, 0x2D366A6F, 0x2D93A639, 0x2EC820B7, 0x2EE206EE,
    0x2F59D6C2, 0x31747345, 0x321A31CE, 0x32412A03, 0x3245C896, 0x3266B406, 0x32909C34, 0x32BC030E,
    0x33AE83CD, 0x33B8AD09, 0x33E084D0, 0x3421F55B, 0x35035D30, 0x35C41466, 0x36122A02, 0x37D996E1,
    0x381809F8, 0x38379935, 0x389B0473, 0x39293480, 0x3A65E599, 0x3A8AAEEF, 0x3A9D2AD2, 0x3B247520,
    0x3B8E026D, 0x3C5775CE, 0x3E552E34, 0x3E985E4D, 0x3ECF2F6C, 0x3F55D94B, 0x3F69A34E, 0x3FD9A92B,
    0x40883EDD, 0x40F542B0, 0x4135760F, 0x419FFB4E, 0x41CDF75C, 0x42A59AE2, 0x4341F9AD, 0x4476C8C8,
    0x450C22DD, 0x4746FC61, 0x47E63940, 0x48D1DF6B, 0x48F189D4, 0x494FAFAE, 0x4960D909, 0x49D97983,
    0x4AEA826D, 0x4C20A301, 0x4C299F49, 0x4C4ECAE2, 0x4C5656C4, 0x4C6FB916, 0x4D17A931, 0x4D21479D,
    0x4D4A4408, 0x4DE8A2C7, 0x4E0BCDA1, 0x4E57BA3F, 0x4EF34235, 0x4FD5CABD, 0x50D7B98A, 0x528F3235,
    0x54763C5C, 0x54B89827, 0x554F73C6, 0x562A9314, 0x56583771, 0x57091078, 0x5727A178, 0x57DCA7C7,
    0x580EFB3E, 0x58AA0CBE, 0x5933376F, 0x599A84FE, 0x59BBDA19, 0x5A0E7CD3, 0x5A3E1AE1, 0x5C15B969,
    0x5C80E275, 0x5D0F9298, 0x5D27D506, 0x60B03D92, 0x60C5BBF0, 0x61172876, 0x6195EF98, 0x620315F7,
    0x634B5F5B, 0x64294363, 0x67A18B64, 0x688D55F4, 0x69318308, 0x6970846A, 0x6B697189, 0x6BFFBEBE,
    0x6E5E2C0A, 0x6E624BB7, 0x6ED4C468, 0x6FA72E98, 0x708CB30A, 0x7090A260, 0x715F6FD5, 0x7346BF06,
    0x747A2E80, 0x74ECFD11, 0x74FB30D6, 0x7524728F, 0x753D0B38, 0x756A3F01, 0x75A2B66E, 0x75AD0958,
    0x75FF14EA, 0x768488CF, 0x78A96960, 0x796A1F2A, 0x7972422E, 0x7A635F64, 0x7B5DF603, 0x7BA67316,
    0x7BEB37B4, 0x7C2FE4B0, 0x7D7C408F, 0x7D7ECCEE, 0x7DC78DAF, 0x7EAC439F, 0x7F6E9B4C, 0x816C5357,
    0x818F19BC, 0x8190EFB9, 0x81B55BE3, 0x820C0C66, 0x82398B06, 0x83A6F855, 0x83D2BDD1, 0x84B421FF,
    0x85FD4E0E, 0x86BAD455, 0x877BA630, 0x8788AFD2, 0x882C7294, 0x88C40EB9, 0x88F3B695, 0x89218095,
    0x894EC6F9, 0x89A13917, 0x89A8D826, 0x8AFA2756, 0x8B9E2B51, 0x8C19CF91, 0x8C1C772F, 0x8CE4E010,
    0x8CFED095, 0x8ED2DDD0, 0x8F35E402, 0x8FFBF352, 0x90FB728B, 0x9165F34A, 0x93C59D7B, 0x946EEAF1,
    0x947D308E, 0x95434B47, 0x95FDD20A, 0x96A2DA06, 0x96B69F10, 0x9744FA41, 0x97B29BB9, 0x97FB82BD,
    0x98834A42, 0x9A27E503, 0x9AB945D0, 0x9C4880C9, 0x9CBD9BB6, 0x9CD8FF3D, 0xA1133816, 0xA15760ED,
    0xA38EE84F, 0xA49ECD22, 0xA516645A, 0xA548C7C2, 0xA5DBC466, 0xA5F07D52, 0xA686D402, 0xA695E5F7,
    0xA71F1EB8, 0xA81036B8, 0xA99A1547, 0xA9B46385, 0xAB96CF01, 0xAC0C448A, 0xAC5BBFF9, 0xAE31274E,
    0xAEC558F3, 0xAFA5CFDA, 0xB02C20C2, 0xB0AF6339, 0xB260DF25, 0xB32752A2, 0xB3D8A9A3, 0xB41CFB79,
    0xB4A5B9C5, 0xB513EFB0, 0xB52A3F73, 0xB5EDD222, 0xB5F23A5A, 0xB614F943, 0xB6420735, 0xB67DEA2C,
    0xB7001402, 0xB8B5876A, 0xB8CBE226, 0xB9371D14, 0xB9AE7279, 0xBA4562E9, 0xBA4CFB8E, 0xBB78BC7C,
    0xBC77D50A, 0xBD18C60D, 0xBD62256E, 0xBDA7CD33, 0xBE4A0197, 0xBFDEFD70, 0xC00B0B62, 0xC03607FF,
    0xC0CD6F40, 0xC117B038, 0xC2580147, 0xC324FEBA, 0xC46081C8, 0xC58C715F, 0xC5A9F211, 0xC5F31C12,
    0xC62659DD, 0xC7363498, 0xC7F245C4, 0xC7FFB6A3, 0xC87C7D4C, 0xC8D1E2AA, 0xCA65E545, 0xCAE840B6,
    0xCB308C9E, 0xCBC643EF, 0xCC330494, 0xCC33657F, 0xCD6EA270, 0xCD71CB0D, 0xCDAA0AAE, 0xCEE6F64D,
    0xD0107523, 0xD0A3E2E9, 0xD17E27FF, 0xD3EC9FE9, 0xD59310A4, 0xD5C3C471, 0xD5CE1398, 0xD64ED341,
    0xD9093AF3, 0xD98CDCB8, 0xD9AC85A8, 0xDA233D76, 0xDAB21D5B, 0xDAF5130D, 0xDCAE70BB, 0xDCBE7CAB,
    0xDD6D4EF2, 0xDE15F555, 0xDE18C1DB, 0xDFFBBCC7, 0xE088AD64, 0xE0C9B9A5, 0xE1040419, 0xE13B8318,
    0xE29AEB61, 0xE31707B1, 0xE38A4011, 0xE45F9177, 0xE460C7DD, 0xE5732C86, 0xE5ED7680, 0xE742EE9B,
    0xE77A393F, 0xE971E30F, 0xEA4E1A1E, 0xEAA61613, 0xEB28698F, 0xEB4066B3, 0xEB8D9E21, 0xEBA8FA2B,
    0xECA2E192, 0xED802095, 0xED8A434B, 0xEED088B0, 0xEF7B508E, 0xEFA389F0, 0xF002201B, 0xF07A91BE,
    0xF0B04300, 0xF0E27C75, 0xF19C7346, 0xF1A9F6B2, 0xF1AB0542, 0xF21B6352, 0xF559FF05, 0xF5CA14C3,
    0xF776A66C, 0xF8C949EC, 0xF927F34A, 0xF9297892, 0xF98D132F, 0xFA151267, 0xFB1D6598, 0xFBB7879A,
    0xFBC312FD, 0xFD0FA52E, 0xFD8E278A, 0xFED5AB47,
};
bool Blocked(uint32_t h) { return std::binary_search(std::begin(kBlocked), std::end(kBlocked), h); }

// Vehicle model names (same list as vehicle_spawn.cpp) to build the VEHICLESPEC_ item name.
const char* const kPvNames[] = {
    "airbus", "airgator", "airmule", "airtug", "akane", "aleutian", "allander", "alvinov1",
    "ambulance", "ambulance2", "animus", "annihilator", "apc", "aphid", "arcturus", "asterope2",
    "astron", "avarus", "azure", "baller2", "baller8", "bandito", "banshee", "barrage",
    "benson", "bfinjection4", "biff", "bison", "bison1800", "bison3800", "bison4", "bison900",
    "blade500", "blast", "blazer4", "blista2", "bmx", "bobcatxl", "bogan", "bombora",
    "boxville", "brigade", "buccaneer", "buffalo", "buffalo6", "buffalo_police", "bulldozer", "burrito",
    "bus2", "buzzard", "caddy", "caddy2", "calder", "calypso", "caracara4x4", "carbonizzare",
    "carbonrs", "cargobob", "cavalcade3", "chavosxs", "cheetah2", "chino", "clarion", "cliffhanger",
    "coach", "coastguard", "comet7", "cometretro", "contender", "coquette", "coquette2", "coquette4",
    "crake", "crane", "crawler", "cretacean", "cruiser", "crusher", "cypher", "declasse500",
    "devanity", "deviant", "dibnah", "digger", "dinghy", "dodo", "dominator", "dominator7",
    "dominator9", "dominatorbuggy", "dominatorclassic", "dorado", "double", "drafter", "dubsta", "dump",
    "duster", "duster2", "dzy", "dzy200", "dzy80", "eboost", "elegy", "emerus",
    "emperor", "enduro", "erode", "esskey", "fcr", "feroci", "firetruk", "firetruk2",
    "flatdeck", "forklift", "fortune", "fr36", "furia", "furrowtc2350", "futo", "ganado",
    "gauntlet4", "gauntlet5", "golfcarthotrod", "granger", "granger3600lx", "gresleyxt", "greta", "grouse",
    "growler", "guardiantx2", "hauler", "hellion", "hemming", "hermes", "hustler", "impaler5",
    "impaler6", "infernus2", "inflatableflamingo", "intruder", "iota", "italirsx", "jet", "jet2",
    "jetmax", "journey", "jubilee", "jugular", "kamacho", "kayak", "landstalker2", "lasso",
    "lazer", "lectro", "lombike", "lowline", "lowline_police", "mallard", "mambagt", "mammatus",
    "manana", "manchez", "marquis", "marshall", "maverick", "mb210", "meritlx", "mesa",
    "metromule", "minivan", "mobilityscooter", "montagne", "montagne_police", "montagnepu", "montagnexl", "moocher",
    "mule", "neon", "nepa", "nightblade2", "nimbe", "nimbus", "outlaw", "packer",
    "paragon", "parkland", "patriot3", "penumbra", "penumbraff", "phantom3", "phoenix", "picador",
    "pmp700", "polmav", "pontoon", "primo", "pulsebike", "ragno", "raiden", "rancher",
    "rebel", "reblagts", "reclaimer", "reclaimerclassic", "rentalbus", "rhino", "rhode", "rhode_police",
    "riata", "riataclassic", "ridgway", "riot", "ripley", "rubble", "ruiner", "rumpo",
    "sanchez", "sandking_4dr", "sandkingxt", "schafter3", "schafters", "schutzen", "scorcher", "seacab",
    "seaenchantress", "seashark", "seasparrow", "sedna", "sentinelclassic2", "sfb1000", "shamal", "shasa",
    "shifter", "shuttle", "skivvy", "slamvan", "sovereign107", "speeder700gt", "speedo", "sprayer",
    "spreader", "spritz", "squalo", "stallion", "stanier", "stanier55", "stanierg2", "stockade",
    "sugoi", "sultan", "sungrazer", "supervolito", "swamp", "swift", "taco", "tailgater2",
    "tao", "telehandler", "tempesta", "thrax", "tiptruck", "torlan", "toros", "towtruck",
    "tractor2", "transgressor", "tribike", "trotter", "tulip", "tulip2", "valkyrie", "vamos",
    "vectre", "verus", "vigero3", "vitello", "vivanite", "volatus", "voyager", "vstr",
    "walton", "wastelander", "wheelchair", "willard", "windsor2", "woodland", "wymankitcar", "xls",
    "yakuruna", "yosemite", "yosemite1500", "youga2", "yougaxl", "zion2", "zombieb", "zorrusso",};

bool ProveInv() {
  static int state = -1;
  if (state >= 0) return state == 1;
  if (!game::Base()) return false;
  const uintptr_t give = ent::Fn("theft.inv.give", kGive, kGiveProof);
  const uintptr_t core = ent::Fn("theft.inv.core", kCore, kCoreProof);
  bool ok = give && core && mem::RelTarget(give + 3, 2, 6) == core;
  for (int i = 0; ok && i < kPieceCount; i++) {
    g_fn[i] = ent::Fn(kPieces[i].name, kPieces[i].rva, kPieces[i].proof);
    ok = g_fn[i] && mem::CallTarget(core + kPieces[i].site) == g_fn[i];
  }
  ok = ok && mem::RelTarget(core + 0xCE, 4, 8) == game::Rva(kNullId) && mem::RelTarget(core + 0x159, 2, 6) == game::Rva(kNullStatus);
  // Removal core: removal-op add, op vtable, and the same alloc / commit.
  g_take = ok ? ent::Fn("theft.inv.takecore", kTakeCore, kTakeCoreProof) : 0;
  g_txAdd = ok ? ent::Fn("theft.inv.txadd", 0x5B66D00, kTxAddProof) : 0;
  ok = ok && g_take && g_txAdd && mem::CallTarget(g_take + 0x50C) == g_txAdd &&
       mem::RelTarget(g_take + 0x480, 3, 7) == game::Rva(kTakeOpVtbl) &&
       mem::CallTarget(g_take + 0x1E4) == g_fn[kAlloc] && mem::CallTarget(g_take + 0x3E7) == g_fn[kCommit];
  state = ok ? 1 : 0;
  Log("veh.theft: inventory route %s", ok ? "proven (bytes)" : "did not match - primary vehicle / impound stay off");
  return ok;
}
bool ProvePvRoute() {
  if (!ProveInv()) return false;
  const uintptr_t vt = game::Rva(kExtraVtbl);
  const bool vtOk = game::InText(ent::RdPtr(vt)) && game::InText(ent::RdPtr(vt + 8));
  const bool natOk = native::Proven(LINK, kLinkProof) && native::Proven(EQUIP, kEquipProof);
  if (!vtOk || !natOk) Log("veh.theft: primary vehicle route - vtable %d natives %d", (int)vtOk, (int)natOk);
  return vtOk && natOk;
}

uintptr_t Store() {
  const uintptr_t comp = ent::Component(ent::LocalPlayer(), ent::C::Inventory);
  const uintptr_t s = comp ? ent::RdPtr(comp + 0x18) : 0;
  return ent::Ok(s) ? s : 0;
}
uint32_t NullStatus() { return ent::Rd<uint32_t>(game::Rva(kNullStatus), 0xFFFFFFFF); }
bool StatusOk(uint32_t st) { return st != NullStatus() && st != 0xFFFFFFFF; }

// Commits a transaction with ops, or releases an empty one the way the core does.
bool Finish(uintptr_t store, uint64_t txn, uint32_t& status) {
  status = 0xFFFFFFFF;
  if (ent::Rd<uint32_t>(txn + 0x16C)) {
    uint64_t slot = txn;
    return ent::Invoke(g_fn[kCommit], nullptr, store, &status, &slot);
  }
  const uintptr_t vt = ent::RdPtr(txn);
  const uintptr_t rel = vt ? ent::RdPtr(vt + 0x18) : 0;
  if (rel && game::InText(rel)) ent::Invoke(rel, nullptr, txn, 1);
  return false;
}

// ---- item instances ------------------------------------------------------------------------
// store+0x10 -> map: u32 group count at +0x60 (low 28 bits), groups at +0x68, 0x190 B per group
// (16 control bytes, instance pointer at +0x20 + i*0x18). Instance: +0x18 i64 amount, +0x20 16-byte
// id, +0x30 container instance, +0x38 def (+8 item hash), +0x40 slot hash, +0x58 owner, +0x80 equipped.
struct Inst { uintptr_t p; int64_t amount; uint64_t id0, id1; uintptr_t box; uint32_t item, slot, owner; uint8_t eq; };
uint32_t DefHash(uintptr_t inst) {
  const uintptr_t def = ent::RdPtr(inst + 0x38);
  return ent::Ok(def) ? ent::Rd<uint32_t>(def + 8) : 0;
}
template <class F> bool ForEachInst(uintptr_t store, F&& f) {
  const uintptr_t map = ent::RdPtr(store + 0x10);
  if (!ent::Ok(map)) return false;
  const uint32_t n = ent::Rd<uint32_t>(map + 0x60) & 0xFFFFFFF;
  const uintptr_t groups = ent::RdPtr(map + 0x68);
  if (n == 0 || n > 0x1000 || !ent::Ok(groups)) return false;
  uint8_t g[0x190];
  for (uint32_t i = 0; i < n; i++) {
    if (!mem::Read(groups + (uintptr_t)i * 0x190, g, sizeof g)) return false;
    for (int k = 0; k < 16; k++) {
      if ((int8_t)g[k] < 0) continue;
      uintptr_t p; std::memcpy(&p, g + 0x20 + k * 0x18, 8);
      if (!ent::Ok(p)) continue;
      uint8_t b[0x88];
      if (!mem::Read(p, b, sizeof b)) continue;
      Inst it{};
      it.p = p;
      std::memcpy(&it.amount, b + 0x18, 8);
      std::memcpy(&it.id0, b + 0x20, 8);
      std::memcpy(&it.id1, b + 0x28, 8);
      std::memcpy(&it.box, b + 0x30, 8);
      std::memcpy(&it.slot, b + 0x40, 4);
      std::memcpy(&it.owner, b + 0x58, 4);
      it.eq = b[0x80];
      it.item = DefHash(p);
      if (!f(it)) return true;
    }
  }
  return true;
}

uint32_t Character() {
  const uintptr_t me = ent::LocalPlayer();
  return me && ModelOf(me) == kLuciaModel ? kLucia : kJason;
}
uint32_t DefaultSlot(uint32_t chr) { return chr == kLucia ? kSlotLucia : kSlotJason; }

struct PvSlot { bool have = false; uint32_t item = 0, slot = 0; uint64_t id0 = 0, id1 = 0; uint8_t eq = 0; };
struct PvState { bool ok = false; uintptr_t box = 0; uint64_t box0 = 0, box1 = 0; PvSlot slot; };
// PV container + the character's current primary vehicle item (preferring the equipped one).
PvState ReadPv(uintptr_t store, uint32_t chr) {
  PvState s;
  ForEachInst(store, [&](const Inst& it) {
    if (it.item != kPvContainer) return true;
    s.box = it.p; s.box0 = it.id0; s.box1 = it.id1;
    return false;
  });
  if (!s.box || (!s.box0 && !s.box1)) return s;
  s.ok = true;
  ForEachInst(store, [&](const Inst& it) {
    if (it.box != s.box) return true;
    const bool mine = it.owner == chr || (it.owner == 0 && it.slot == DefaultSlot(chr));
    if (!mine) return true;
    if (s.slot.have && it.eq != 1) return true;
    s.slot = {true, it.item, it.slot, it.id0, it.id1, it.eq};
    return true;
  });
  return s;
}

// Registry of item definitions: [image+0xABB75A0] -> +0x58 entries (0x68 B, sorted u32 hash),
// +0x60 u16 count; vehicle spec items have type 0xDD245B9C at +0x18.
bool IsSpecItem(uint32_t h) {
  const uintptr_t r = ent::RdPtr(game::Rva(kRegistry));
  if (!ent::Ok(r)) return false;
  const uintptr_t e = ent::RdPtr(r + 0x58);
  const uint32_t n = ent::Rd<uint16_t>(r + 0x60);
  if (!ent::Ok(e) || !n) return false;
  uint32_t lo = 0, hi = n;
  for (int guard = 0; lo < hi && guard < 32; guard++) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (ent::Rd<uint32_t>(e + (uintptr_t)mid * 0x68) < h) lo = mid + 1; else hi = mid;
  }
  if (lo >= n) return false;
  const uintptr_t at = e + (uintptr_t)lo * 0x68;
  return ent::Rd<uint32_t>(at) == h && ent::Rd<uint32_t>(at + 0x18) == kSpecType;
}
// VEHICLESPEC_<MODEL><suffix> for the first suffix the game knows.
uint32_t SpecItemFor(uint32_t model, std::string& name) {
  static const char* const kSuffix[] = {"_BASE_SPEC_ITEM", "_BASE_SPEC", "_SPEC_ITEM", "_SPEC"};
  for (const char* n : kPvNames) {
    if (world::Joaat(n) != model) continue;
    name = n;
    std::string up(n);
    for (char& c : up) c = (char)std::toupper((unsigned char)c);
    for (const char* sfx : kSuffix) {
      const uint32_t h = world::Joaat("VEHICLESPEC_" + up + sfx);
      if (Blocked(h)) continue;
      if (IsSpecItem(h)) return h;
    }
    return 0;
  }
  return 0;
}

// ---- primary vehicle job ---------------------------------------------------------------------
enum class Step { Idle, WaitRemove, WaitAdd };
struct Job {
  Step step = Step::Idle;
  Handle veh;
  uint32_t item = 0, chr = 0, tag = 0, owner = 0;
  uint64_t old0 = 0, old1 = 0, box0 = 0, box1 = 0;
  uint64_t t0 = 0;
  std::string name;
} g_job;

bool RemoveInstance(uintptr_t store, uint32_t item, uint64_t id0, uint64_t id1) {
  uint64_t txn = 0;
  if (!ent::Invoke(g_fn[kAlloc], &txn, store, kReasonTake, 0, 0) || !ent::Ok(txn)) return false;
  alignas(16) uint8_t op[0x80] = {};
  const uint64_t vt = game::Rva(kTakeOpVtbl);
  const int64_t one = 1;
  std::memcpy(op, &vt, 8);
  std::memcpy(op + 0x10, &kReasonTake, 4);
  std::memcpy(op + 0x18, &id0, 8);
  std::memcpy(op + 0x20, &id1, 8);
  std::memcpy(op + 0x28, &one, 8);
  std::memcpy(op + 0x30, &item, 4);
  ent::Invoke(g_txAdd, nullptr, txn, op, 0);
  uint32_t st = 0;
  const bool sent = Finish(store, txn, st);
  Log("veh.theft: pv - remove old item %08X -> %s, status %08X", item, sent ? "committed" : "no op", st);
  return sent && StatusOk(st);
}

bool AddPvItem(uintptr_t store, const Job& j) {
  alignas(16) uint8_t nullId[16];
  if (!mem::Read(game::Rva(kNullId), nullId, 16)) return false;
  uint64_t txn = 0;
  if (!ent::Invoke(g_fn[kAlloc], &txn, store, kReasonGive, 0, 0) || !ent::Ok(txn)) return false;
  alignas(16) uint8_t req[0x400] = {};
  alignas(16) uint64_t place[2] = {j.box0, j.box1};
  alignas(16) uint8_t id[16];
  std::memcpy(id, nullId, 16);
  // Slot-property block: vtable, owner character, property key, flag (same as the reference).
  alignas(16) uint8_t extra[0x40] = {};
  const uint64_t vt = game::Rva(kExtraVtbl);
  std::memcpy(extra, &vt, 8);
  std::memcpy(extra + 0x10, &j.chr, 4);
  std::memcpy(extra + 0x14, &kExtraKey, 4);
  extra[0x38] = 1;
  const uint64_t a[10] = {(uint64_t)req, j.item, 1, (uint64_t)place, j.tag, 1, kReasonGive, (uint64_t)id, (uint64_t)extra, 1};
  if (!ent::Call10(g_fn[kRequest], nullptr, a)) { Log("veh.theft: pv - request faulted"); return false; }
  ent::Invoke(g_fn[kAdd], nullptr, txn, req, 0);
  ent::Invoke(g_fn[kDestroy], nullptr, req);
  uint32_t st = 0;
  const bool sent = Finish(store, txn, st);
  Log("veh.theft: pv - add %08X (%s) for %08X slot %08X -> %s, status %08X", j.item, j.name.c_str(), j.chr, j.tag,
      sent ? "committed" : "no op", st);
  return sent && StatusOk(st);
}

void LinkAndEquip(const Job& j, uint64_t id0, uint64_t id1) {
  alignas(16) uint64_t id[2] = {id0, id1};
  if (Check(kRegister)) Register(j.veh);
  native::Call(LINK, j.owner, j.veh, (void*)id);
  const int32_t r = native::Call<int32_t>(EQUIP, j.owner, (void*)id, true, kReasonGive);
  Log("veh.theft: pv registered %08X (%s) for %08X - link sent, equip -> %d", j.item, j.name.c_str(), j.chr, r);
  ui::NotifyKey("veh.theft.msg.pvdone", j.name.c_str());
}

void Fail(const char* why, const char* key) {
  Log("veh.theft: pv - %s", why);
  ui::NotifyKey(key);
  g_job = Job{};
}

void PvStart() {
  if (g_job.step != Step::Idle) { ui::NotifyKey("veh.theft.msg.pvbusy"); return; }
  const Handle v = world::PlayerVehicle();
  if (!v.Valid()) { ui::NotifyKey("veh.theft.msg.need"); return; }
  uint32_t model = 0;
  {
    Locked l;
    const uintptr_t e = l.held ? VehEntity(v) : 0;
    model = e ? ModelOf(e) : 0;
  }
  Job j;
  j.veh = v;
  j.item = model ? SpecItemFor(model, j.name) : 0;
  if (!j.item) {
    Log("veh.theft: pv - model %08X (%s) has no usable VEHICLESPEC item", model, j.name.c_str());
    ui::NotifyKey("veh.theft.msg.pvnoitem");
    return;
  }
  const uintptr_t store = Store();
  if (!store) { Fail("no inventory", "common.failed"); return; }
  j.owner = ent::Rd<uint32_t>(store + 8);
  j.chr = Character();
  const PvState s = ReadPv(store, j.chr);
  if (!s.ok) { Fail("garage container not found", "veh.theft.msg.pvnobox"); return; }
  j.box0 = s.box0; j.box1 = s.box1;
  j.tag = s.slot.have && s.slot.slot ? s.slot.slot : DefaultSlot(j.chr);
  Log("veh.theft: pv - start %s item %08X char %08X owner %08X current %08X%s", j.name.c_str(), j.item, j.chr, j.owner,
      s.slot.item, s.slot.have ? "" : " (none)");
  if (s.slot.have && s.slot.item == j.item) {   // same model already: just point it at this car
    LinkAndEquip(j, s.slot.id0, s.slot.id1);
    return;
  }
  j.t0 = NowMs();
  if (s.slot.have) {
    j.old0 = s.slot.id0; j.old1 = s.slot.id1;
    if (!RemoveInstance(store, s.slot.item, s.slot.id0, s.slot.id1)) { Fail("game refused removing the old vehicle", "veh.theft.msg.pvrefused"); return; }
    j.step = Step::WaitRemove;
  } else {
    if (!AddPvItem(store, j)) { Fail("game refused adding the vehicle", "veh.theft.msg.pvrefused"); return; }
    j.step = Step::WaitAdd;
  }
  g_job = j;
  ui::NotifyKey("veh.theft.msg.pvwait");
}

void PvTick(uint64_t now) {
  Job& j = g_job;
  if (j.step == Step::Idle || now - j.t0 < 700) return;
  const uintptr_t store = Store();
  if (!store) { Fail("inventory gone", "common.failed"); return; }
  const PvState s = ReadPv(store, j.chr);
  if (j.step == Step::WaitRemove) {
    const bool gone = s.ok && (!s.slot.have || s.slot.id0 != j.old0 || s.slot.id1 != j.old1);
    if (gone) {
      if (!AddPvItem(store, j)) { Fail("game refused adding the vehicle", "veh.theft.msg.pvrefused"); return; }
      j.step = Step::WaitAdd;
      j.t0 = now;
    } else if (now - j.t0 > 5000) {
      Fail("old vehicle still in the slot after 5 s", "veh.theft.msg.pvrefused");
    }
    return;
  }
  // WaitAdd: the new item shows up in the slot, then link + equip.
  if (s.ok && s.slot.have && s.slot.item == j.item && (s.slot.id0 != j.old0 || s.slot.id1 != j.old1)) {
    const Job done = j;
    g_job = Job{};
    LinkAndEquip(done, s.slot.id0, s.slot.id1);
  } else if (now - j.t0 > 8000) {
    Fail("new vehicle item did not appear within 8 s", "veh.theft.msg.pvrefused");
  }
}

std::atomic<int> g_pvShown{-1};   // -1 unknown, 0 none, else index+1 into kPvNames
std::string PvText() {
  const int i = g_pvShown.load();
  if (i < 0) return i18n::T("veh.theft.pv.o.unk");
  if (i == 0) return i18n::T("veh.theft.pv.o.none");
  return kPvNames[i - 1];
}
void PvInfoTick() {
  const uintptr_t store = Store();
  if (!store) { g_pvShown = -1; return; }
  const PvState s = ReadPv(store, Character());
  if (!s.ok) { g_pvShown = -1; return; }
  if (!s.slot.have) { g_pvShown = 0; return; }
  static const char* const kSuffix[] = {"_BASE_SPEC_ITEM", "_BASE_SPEC", "_SPEC_ITEM", "_SPEC"};
  for (size_t i = 0; i < std::size(kPvNames); i++) {
    std::string up(kPvNames[i]);
    for (char& c : up) c = (char)std::toupper((unsigned char)c);
    for (const char* sfx : kSuffix)
      if (world::Joaat("VEHICLESPEC_" + up + sfx) == s.slot.item) { g_pvShown = (int)i + 1; return; }
  }
  g_pvShown = -1;
}

// ---- impound: fee waiver, debt, scan ---------------------------------------------------------
// Fee items are the item names starting with FEE_ in the game's item-name map [image+0x99FED10]:
// +0x10 u32 group count (low 28 bits, power of two), +0x18 groups; 0x110 B per group (16 control
// bytes, then 16 entries {u32 hash, char* name}). Their cash prices sit in the buy price list
// (same layout as money.cpp); we zero them and keep the originals to put back.
std::vector<uint32_t> g_fees;   // sorted fee item hashes
int g_feeScan = -1;             // -1 not started, else next group; g_feeGroups when done
uint32_t g_feeGroups = 0;
uintptr_t g_feeGroupsAt = 0;
bool g_feeWanted = false;       // apply when the scan finishes / after a price list reload
struct FeePatch { uintptr_t at; uint32_t orig; };
std::vector<FeePatch> g_feePatch;
uintptr_t g_feeRoot = 0, g_feeRecs = 0;

bool FeeScanBegin() {
  const uintptr_t m = ent::RdPtr(game::Rva(kNameMap));
  if (!ent::Ok(m)) return false;
  const uint32_t n = ent::Rd<uint32_t>(m + 0x10) & 0xFFFFFFF;
  const uintptr_t groups = ent::RdPtr(m + 0x18);
  if (!n || (n & (n - 1)) || n > 0x100000 || !ent::Ok(groups)) return false;
  g_feeGroups = n;
  g_feeGroupsAt = groups;
  g_feeScan = 0;
  g_fees.clear();
  return true;
}
// Scans up to `budget` groups. True when the whole map has been read.
bool FeeScanStep(uint32_t budget) {
  uint8_t g[0x110];
  static int s_bad = 0;
  for (uint32_t b = 0; b < budget && (uint32_t)g_feeScan < g_feeGroups; b++, g_feeScan++) {
    if (!mem::Read(g_feeGroupsAt + (uintptr_t)g_feeScan * 0x110, g, sizeof g)) continue;
    for (int k = 0; k < 16; k++) {
      if (g[k] >= 0x80) continue;
      uint32_t h; uintptr_t name;
      std::memcpy(&h, g + 0x10 + k * 0x10, 4);
      std::memcpy(&name, g + 0x18 + k * 0x10, 8);
      if (!h || name < 0x10000) continue;
      char s[64] = {};
      if (!mem::Read(name, s, 5) || std::memcmp(s, "FEE_", 4) != 0) continue;
      mem::Read(name, s, sizeof s - 1);
      s[sizeof s - 1] = 0;
      if (world::Joaat(s) != h) s_bad++;
      if (!Blocked(h)) g_fees.push_back(h);
    }
  }
  if ((uint32_t)g_feeScan < g_feeGroups) return false;
  std::sort(g_fees.begin(), g_fees.end());
  g_fees.erase(std::unique(g_fees.begin(), g_fees.end()), g_fees.end());
  Log("veh.theft: impound - %zu FEE_ items found (%d name/hash mismatches)", g_fees.size(), s_bad);
  return true;
}

void FeeRestore() {
  int n = 0;
  for (auto& p : g_feePatch)
    if (ent::Rd<uint32_t>(p.at, 1) == 0 && mem::Put<uint32_t>(p.at, p.orig)) n++;
  if (!g_feePatch.empty()) Log("veh.theft: impound - restored %d of %zu fee prices", n, g_feePatch.size());
  g_feePatch.clear();
  g_feeRoot = g_feeRecs = 0;
}
// Zeroes every cash price of a fee record. Returns the number of prices now at zero, -1 if the list is unreadable.
int FeeApply() {
  const uintptr_t root = ent::RdPtr(game::Rva(kPriceRoot));
  if (!ent::Ok(root)) return -1;
  const uintptr_t recs = ent::RdPtr(root + 0x30);
  const uint32_t n = ent::Rd<uint16_t>(root + 0x38);
  if (!ent::Ok(recs) || n == 0 || n > 0x8000) return -1;
  std::vector<uint8_t> rec((size_t)n * 0x28);
  if (!mem::Read(recs, rec.data(), rec.size())) return -1;
  int count = 0;
  for (uint32_t r = 0; r < n; r++) {
    const uint8_t* R = rec.data() + (size_t)r * 0x28;
    uint32_t id; std::memcpy(&id, R, 4);
    if (!std::binary_search(g_fees.begin(), g_fees.end(), id)) continue;
    uintptr_t opts; std::memcpy(&opts, R + 0x18, 8);
    uint16_t nOpt; std::memcpy(&nOpt, R + 0x20, 2);
    if (!nOpt || !ent::Ok(opts) || nOpt > 0x40) continue;
    uint8_t ob[0x40 * 0x30];
    if (!mem::Read(opts, ob, (size_t)nOpt * 0x30)) continue;
    for (uint32_t o = 0; o < nOpt; o++) {
      uintptr_t prices; std::memcpy(&prices, ob + o * 0x30 + 0x10, 8);
      uint16_t nPr; std::memcpy(&nPr, ob + o * 0x30 + 0x18, 2);
      if (!nPr || !ent::Ok(prices) || nPr > 0x40) continue;
      uint32_t pb[0x40 * 2];
      if (!mem::Read(prices, pb, (size_t)nPr * 8)) continue;
      for (uint32_t k = 0; k < nPr; k++) {
        if (pb[k * 2] != kCash) continue;
        const uintptr_t at = prices + (uintptr_t)k * 8 + 4;
        const uint32_t cur = pb[k * 2 + 1];
        if (cur) {
          bool known = false;
          for (auto& p : g_feePatch) if (p.at == at) { known = true; break; }
          if (!known && mem::Put<uint32_t>(at, 0)) g_feePatch.push_back({at, cur});
        }
        count++;
      }
    }
  }
  g_feeRoot = root;
  g_feeRecs = recs;
  Log("veh.theft: impound - fee prices zeroed: %d cash price(s) on %zu fee item(s), %zu changed", count, g_fees.size(), g_feePatch.size());
  return count;
}

// Debt: instances of item 0x04744B07 (amount at +0x18); removed through the game's removal core.
int64_t DebtTotal(uintptr_t store) {
  int64_t total = 0;
  ForEachInst(store, [&](const Inst& it) {
    if (it.item == kDebtItem && it.amount > 0 && it.amount < 1000000000000ll) total += it.amount;
    return true;
  });
  return total;
}
bool ClearDebt(uintptr_t store, int64_t& was) {
  was = DebtTotal(store);
  if (was <= 0) return true;
  uint32_t status = 0xFFFFFFFF;
  uint8_t flags = kTakeFlags;
  if (!ent::Invoke(g_take, nullptr, store, &status, kDebtItem, was, kTakeMode, kReasonTake, &flags, 0)) return false;
  Log("veh.theft: impound - clear debt %lld -> status %08X", (long long)was, status);
  return StatusOk(status);
}

struct ImpoundCount { int impounded = 0, reclaimable = 0; };
ImpoundCount ScanImpound(uintptr_t store) {
  ImpoundCount c;
  std::unordered_map<uintptr_t, uint32_t> boxes;
  ForEachInst(store, [&](const Inst& it) {
    if (it.amount <= 0 || !ent::Ok(it.box) || Blocked(it.item)) return true;
    auto f = boxes.find(it.box);
    const uint32_t bh = f != boxes.end() ? f->second : (boxes[it.box] = DefHash(it.box));
    if (bh == kImpoundA || bh == kImpoundB) c.impounded++;
    else if (bh == kReclaimBox) c.reclaimable++;
    return true;
  });
  return c;
}
std::atomic<int> g_impShown{-1}, g_recShown{-1};

void ReclaimFinish() {
  const uintptr_t store = Store();
  if (!store) { ui::NotifyKey("common.failed"); return; }
  const int fees = FeeApply();
  int64_t debt = 0;
  const bool debtOk = ClearDebt(store, debt);
  const ImpoundCount c = ScanImpound(store);
  g_impShown = c.impounded;
  g_recShown = c.reclaimable;
  Log("veh.theft: impound free (%d fee price(s) waived, debt %lld %s): %d impounded, %d reclaimable", fees, (long long)debt,
      debtOk ? "cleared" : "refused", c.impounded, c.reclaimable);
  ui::NotifyKey("veh.theft.msg.reclaim", fees < 0 ? 0 : fees, c.impounded, c.reclaimable);
  if (!debtOk) ui::NotifyKey("veh.theft.msg.debtrefused");
}

void ReclaimStart() {
  g_feeWanted = true;
  if (g_feeScan >= 0 && (uint32_t)g_feeScan >= g_feeGroups && g_feeGroups) { ReclaimFinish(); return; }
  if (g_feeScan < 0 && !FeeScanBegin()) {
    Log("veh.theft: impound - item-name map not readable, fees not waived");
    g_feeScan = -1;
  }
  if (g_feeScan < 0) { ReclaimFinish(); return; }
  ui::NotifyKey("veh.theft.msg.feescan");
}

void SaveTick(uint64_t now) {
  PvTick(now);
  // Fee scan in slices (the name map can be large), then finish the reclaim.
  if (g_feeWanted && g_feeScan >= 0 && (uint32_t)g_feeScan < g_feeGroups) {
    if (FeeScanStep(512)) ReclaimFinish();
    return;
  }
  // The game can reload its price list: re-apply on the new one.
  static uint64_t nextCheck = 0;
  if (g_feeWanted && !g_feePatch.empty() && now >= nextCheck) {
    nextCheck = now + 2000;
    const uintptr_t root = ent::RdPtr(game::Rva(kPriceRoot));
    const uintptr_t recs = root ? ent::RdPtr(root + 0x30) : 0;
    if (root != g_feeRoot || recs != g_feeRecs) {
      Log("veh.theft: impound - price list reloaded, waiving fees again");
      g_feePatch.clear();
      FeeApply();
    }
  }
  static uint64_t nextInfo = 0;
  if (now >= nextInfo) {
    nextInfo = now + 3000;
    PvInfoTick();
  }
}
}  // namespace pv

bool ProvePv() { return pv::ProvePvRoute() && Check(kRegister) && Check(kTracker); }
bool ProveFees() { return pv::ProveInv(); }

}  // namespace

CPV_GROUP(VehicleTheft, 33) {
  i18n::Add(kStrings);
  auto& pg = ui::Tab("vehicle").Sub("veh.x.theft");

  pg.Separator("veh.theft.sec.aim");
  pg.Action("veh.theft.unlockaim", [] {
    WithAimed([](Handle v) { UnlockLogged(v, "unlock aimed"); ui::NotifyKey("veh.theft.msg.unlocked"); });
  }).When(Avail(kAim), "common.unavailable");
  pg.Toggle("veh.theft.autoaim", &g_autoAim).When(Avail(kAim), "common.unavailable");
  pg.Action("veh.theft.registeraim", [] {
    WithAimed([](Handle v) {
      if (!Check(kRegister)) { ui::NotifyKey("common.unavailable"); return; }
      Register(v);
      ui::NotifyKey("veh.theft.msg.registered");
    });
  }).When(Avail(kAim), "common.unavailable");
  pg.Action("veh.theft.enteraim", [] {
    WithAimed([](Handle v) {
      Seat seat = Seat::Unknown;
      {
        Locked l;
        const uintptr_t e = l.held ? VehEntity(v) : 0;
        if (e) seat = DriverSeat(e);
      }
      if (seat == Seat::Taken) { ui::NotifyKey("veh.theft.msg.seattaken"); return; }
      Log("veh.theft: enter aimed vehicle (seat %s)", seat == Seat::Free ? "free" : "unknown");
      EnterVehicle(v);
    });
  }).When(Avail(kAim, kPool), "common.unavailable");
  pg.Action("veh.theft.lockaim", [] {
    WithAimed([](Handle v) {
      LockDoors(v);
      Log("veh.theft: locked aimed vehicle (door-lock value now %d)", LockValueOf(v));
      ui::NotifyKey("veh.theft.msg.locked");
    });
  }).When(Avail(kAim), "common.unavailable");

  pg.Separator("veh.theft.sec.near");
  pg.Action("veh.theft.unlocknear", [] {
    if (!NearCooldown()) return;
    script::Run([] {
      ProveLockValue();
      const Pick p = Nearest("unlock nearest", 15.f, true, false);
      if (!p.h.Valid()) { ui::NotifyKey("veh.theft.msg.nonear", 15); return; }
      Unlock(p.h);
      int after = -1;
      {
        Locked l;
        if (l.held && VehEntity(p.h) == p.e) after = LockValue(p.e);
      }
      Log("veh.theft: unlocked nearest vehicle %p at %.0f m (door-lock value %d -> %d)", (void*)p.e, p.dist, p.lockBefore, after);
      ui::NotifyKey("veh.theft.msg.unlockednear", (int)(p.dist + 0.5f));
    });
  }).When(Avail(kPool), "common.unavailable");
  pg.Action("veh.theft.warpnear", [] {
    if (!NearCooldown()) return;
    script::Run([] {
      const Pick p = Nearest("warp into nearest", 75.f, false, true);
      if (!p.h.Valid()) { ui::NotifyKey("veh.theft.msg.nofree", 75); return; }
      Log("veh.theft: warp into %p at %.0f m", (void*)p.e, p.dist);
      EnterVehicle(p.h);
    });
  }).When(Avail(kPool), "common.unavailable");
  pg.Toggle("veh.theft.breakin", &g_breakIn).When(Avail(kPool), "common.unavailable");

  pg.Separator("veh.theft.sec.mine");
  pg.Action("veh.theft.register", [] {
    script::Run([] {
      const Handle v = world::PlayerVehicle();
      if (!v.Valid()) { ui::NotifyKey("veh.theft.msg.need"); return; }
      if (!Check(kRegister)) { ui::NotifyKey("common.unavailable"); return; }
      Register(v);
      ui::NotifyKey("veh.theft.msg.registered");
    });
  }).When(Avail(kRegister), "common.unavailable");
  pg.Toggle("veh.theft.autoregister", &g_autoReg).When(Avail(kRegister), "common.unavailable");
  pg.Action("veh.theft.lockmine", [] {
    script::Run([] {
      Handle v = world::PlayerVehicle();
      if (!v.Valid()) v = world::LastVehicle();
      if (!v.Valid()) { ui::NotifyKey("veh.theft.msg.nolast"); return; }
      LockDoors(v);
      Log("veh.theft: locked current/last vehicle");
      ui::NotifyKey("veh.theft.msg.locked");
    });
  }).When(Avail(kUnlock), "common.unavailable");
  auto& more = pg.Sub("veh.theft.more");
  more.Action("veh.theft.police", [] { script::Run(&PoliceConvert); }).When(Avail(kPolice), "common.unavailable");
  more.Separator("veh.theft.sec.save");
  more.Info("veh.theft.pvinfo", [] { return pv::PvText(); });
  more.Action("veh.theft.pvset", [] { script::Run(&pv::PvStart); }).Confirm().When(Avail(kPv), "common.unavailable");
  more.Info("veh.theft.impinfo", [] {
    const int a = pv::g_impShown.load(), b = pv::g_recShown.load();
    if (a < 0) return std::string(i18n::T("veh.theft.pv.o.unk"));
    char t[96];
    snprintf(t, sizeof t, i18n::T("veh.theft.imp.fmt"), a, b);
    return std::string(t);
  });
  more.Action("veh.theft.reclaim", [] { script::Run(&pv::ReclaimStart); }).Confirm().When(Avail(kFees), "common.unavailable");
  more.Action("veh.theft.feerestore", [] {
    script::Run([] { pv::g_feeWanted = false; pv::FeeRestore(); ui::NotifyKey("veh.theft.msg.feerestored"); });
  }).When(Avail(kFees), "common.unavailable");
  // Fee prices are patched in memory only: put them back when the trainer unloads.
  features::OnShutdown([] { script::RunSync([] { pv::g_feeWanted = false; pv::FeeRestore(); }, 800); });

  pg.Separator("veh.theft.sec.trk");
  pg.Info("veh.theft.trkinfo", [] { return TrkText(); });
  pg.Action("veh.theft.trkremove", [] {
    script::Run([] {
      const Handle v = world::PlayerVehicle();
      if (!v.Valid()) { ui::NotifyKey("veh.theft.msg.need"); return; }
      NotifyTrk(RemoveTracker(v));
    });
  }).When(Avail(kTracker), "common.unavailable");
  pg.Toggle("veh.theft.autotrk", &g_autoTrk).When(Avail(kTracker), "common.unavailable");

  script::Every("veh.theft", &Tick);
}
