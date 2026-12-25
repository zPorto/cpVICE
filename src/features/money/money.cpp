// cpVICE - Money & items tab.
// Balances, payments and items go through the game's own inventory code (see docs/features/money.md):
//  * balances: the game's getters for the local player's cash, bank, stash and total;
//  * paying in: the game's item "give" (the same routine its own scripts use), item = cash;
//  * taking out: the game's item removal core, capped to what is in your pocket and checked
//    afterwards so bank and stash are never touched;
//  * shop prices: the cash amounts in the game's price list, patched reversibly.
// Every game function is byte-proven before the first call; if a proof fails the item greys out.
#include "../features.hpp"
#include "../../game/ent.hpp"
#include <algorithm>
#include <array>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <cinttypes>
#include <cmath>

using namespace cpv;

namespace {
// ---- game constants (1.0.2.1) -------------------------------------------------------------
constexpr uint32_t kCash = 0x7C407083;         // item: cash (joaat)
constexpr uint32_t kReasonGive = 0x694CF143;   // payment reason used for grants
constexpr uint32_t kReasonTake = 0x518E5C1C;   // removal reason the game's own "set count" uses
constexpr uint32_t kTakeMode = 0xB0117842;     // fixed argument the game's removal wrapper passes
constexpr uint8_t kTakeFlags = 0x22;           // flags byte the game's removal wrapper passes
constexpr uint32_t kNullStatus = 0xAB3CD80;    // global: status written when nothing happened
constexpr uint32_t kPriceRoot = 0xABB9AA8;     // global: price list root

// Byte proofs (checked against the game binary).
constexpr const char* kGiveProof = "4D 85 C9 0F 8F A7 7E CC 01 8B 05 41 04 94 09 89 02 C3";
constexpr const char* kTakeProof = "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 78 01 00 00 48 83 3D";
// Outer getters: read the local player, resolve its inventory, jump to the tail at +0x30.
constexpr const char* kGetterHead = "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 17 8B 88 9C 00 00 00 E8 ?? ?? ?? ?? 48 89 C1 48 83 C4 28 E9";
struct Getter { const char* name; uint32_t rva, tail; const char* tailProof; };
const Getter kGetters[] = {
    {"money.get.cash", 0xB7C9E0, 0xB7CA10, "48 85 C9 74 10 BA 83 70 40 7C 41 B8 61 DE F2 96 E9"},   // pocket container
    // Bank = containers 0x545AA73A + 0x3CC9BCDC, stash = container 0xA1768710 (account table and
    // balance labels: see docs/features/money.md).
    {"money.get.bank", 0xB7C910, 0xB7C940, "56 57 48 83 EC 28 48 85 C9 74 33 BA 83 70 40 7C 41 B8 3A A7 5A 54"},
    {"money.get.stash", 0xB7C990, 0xB7C9C0, "48 85 C9 74 10 BA 83 70 40 7C 41 B8 10 87 76 A1 E9"},
    {"money.get.total", 0xB7CA30, 0xB7CAA0, "56 57 53 48 83 EC 20 48 85 C9 74 51 48 89 CE E8"},
};
enum Acct { kPocket = 0, kBank, kStash, kTotal, kAccts };

// ---- strings -------------------------------------------------------------------------------
CPV_STRINGS(kStrings) = {
    {"money.sec.bal", "Balances", "Saldos", "Saldos"},
    {"money.cash", "Cash", "Dinheiro", "Efectivo"},
    {"money.cash.d", "Money in your pocket.", "Dinheiro no seu bolso.", "Dinero en tu bolsillo."},
    {"money.bank", "Bank", "Banco", "Banco"},
    {"money.bank.d", "Your bank account, checking and savings together.", "Sua conta no banco, corrente e poupança juntas.", "Tu cuenta del banco, corriente y ahorro juntas."},
    {"money.stash", "Stash", "Esconderijo", "Alijo"},
    {"money.stash.d", "Cash kept in your stash at the safehouse, motel or apartment.", "Dinheiro guardado no esconderijo do refúgio, motel ou apartamento.", "Efectivo guardado en el alijo del piso franco, motel o apartamento."},
    {"money.total", "Total", "Total", "Total"},
    {"money.total.d", "Everything you own in cash, bank and stash together.", "Tudo o que você tem em dinheiro, banco e esconderijo.", "Todo lo que tienes en efectivo, banco y alijo."},

    {"money.sec.cash", "Cash", "Dinheiro", "Efectivo"},
    {"money.addv", "Amount", "Quantia", "Cantidad"},
    {"money.addv.d", "How much Add cash gives. Type the exact amount with the number keys and press Enter (Esc cancels, Ctrl+V pastes), or use Left/Right for common amounts.", "Quanto Adicionar dinheiro dá. Digite o valor exato com as teclas numéricas e aperte Enter (Esc cancela, Ctrl+V cola), ou use Esquerda/Direita para valores comuns.", "Cuánto da Añadir efectivo. Escribe la cantidad exacta con las teclas numéricas y pulsa Enter (Esc cancela, Ctrl+V pega), o usa Izquierda/Derecha para cantidades comunes."},
    {"money.add", "Add cash", "Adicionar dinheiro", "Añadir efectivo"},
    {"money.add.d", "Pays the amount above into your pocket through the game's own payment. Only what fits under your cash limit goes in.", "Paga a quantia acima no seu bolso pelo pagamento do próprio jogo. Só entra o que cabe no seu limite de dinheiro.", "Te paga la cantidad de arriba en el bolsillo con el pago del propio juego. Solo entra lo que cabe en tu límite de efectivo."},
    {"money.cashv", "Set cash to", "Definir dinheiro para", "Fijar efectivo en"},
    {"money.cashv.d", "The cash balance Set cash aims for. Type the exact amount with the number keys and press Enter (Esc cancels, Ctrl+V pastes), or use Left/Right for common amounts.", "O saldo em dinheiro que Definir dinheiro busca. Digite o valor exato com as teclas numéricas e aperte Enter (Esc cancela, Ctrl+V cola), ou use Esquerda/Direita para valores comuns.", "El saldo de efectivo que busca Fijar efectivo. Escribe la cantidad exacta con las teclas numéricas y pulsa Enter (Esc cancela, Ctrl+V pega), o usa Izquierda/Derecha para cantidades comunes."},
    {"money.set", "Set cash", "Definir dinheiro", "Fijar efectivo"},
    {"money.set.d", "Makes your pocket cash exactly the target, adding or taking the difference through the game's own payment; kept in your save, so save manually first. Your cash limit grows with the story: above it, only what fits goes in.", "Deixa o dinheiro do bolso exatamente no valor, somando ou tirando a diferença pelo pagamento do próprio jogo; fica no save, então salve manualmente antes. Seu limite de dinheiro cresce com a história: acima dele, só entra o que cabe.", "Deja tu efectivo exactamente en el valor, sumando o quitando la diferencia con el pago del propio juego; queda en tu partida, así que guarda a mano antes. Tu límite de efectivo crece con la historia: por encima, solo entra lo que cabe."},
    {"money.earn", "Earnings multiplier", "Multiplicador de ganhos", "Multiplicador de ganancias"},
    {"money.earn.d", "Whenever the game pays you, you get that many times as much. Left/Right sets the multiplier.", "Sempre que o jogo te paga, você recebe essa quantidade de vezes. Esquerda/Direita ajusta.", "Cada vez que el juego te paga, recibes esas veces más. Izquierda/Derecha lo ajusta."},

    {"money.sec.bankops", "Bank & stash", "Banco e esconderijo", "Banco y alijo"},
    {"money.bankv", "Set bank to", "Definir banco para", "Fijar banco en"},
    {"money.bankv.d", "The bank balance Set bank aims for. Type the exact amount with the number keys and press Enter (Esc cancels, Ctrl+V pastes), or use Left/Right for common amounts.", "O saldo do banco que Definir banco busca. Digite o valor exato com as teclas numéricas e aperte Enter (Esc cancela, Ctrl+V cola), ou use Esquerda/Direita para valores comuns.", "El saldo del banco que busca Fijar banco. Escribe la cantidad exacta con las teclas numéricas y pulsa Enter (Esc cancela, Ctrl+V pega), o usa Izquierda/Derecha para cantidades comunes."},
    {"money.bankset", "Set bank", "Definir banco", "Fijar banco"},
    {"money.bankset.d", "Makes your bank exactly the target through the game's own payments: raising a bank that holds money empties it first and pays the new total in, lowering takes the difference out (experimental). Kept in your save: save manually first. The account opens in the story and its limit grows with story bank upgrades (about $2.1M at most); above it only what fits goes in.", "Deixa o banco exatamente no valor pelos pagamentos do próprio jogo: aumentar um banco com dinheiro esvazia antes e deposita o novo total, diminuir tira a diferença (experimental). Fica no save: salve manualmente antes. A conta abre na história e o limite cresce com as melhorias de banco da história (cerca de $2,1 mi no máximo); acima disso só entra o que cabe.", "Deja tu banco exactamente en el valor con los pagos del propio juego: subir un banco con dinero lo vacía antes e ingresa el nuevo total, bajarlo quita la diferencia (experimental). Queda en tu partida: guarda a mano antes. La cuenta se abre en la historia y su límite crece con las mejoras de banco de la historia (unos $2,1 M como máximo); por encima solo entra lo que cabe."},
    {"money.sec.limits", "Bank limit", "Limite do banco", "Límite del banco"},
    {"money.bankcap", "Unlimited bank cap", "Banco sem limite", "Banco sin límite"},
    {"money.bankcap.d", "EXPERIMENTAL. While on, your bank can hold up to $2,000,000,000: the trainer raises the limit of one bank tier you own in the game's data. Turning it off puts the limits back. Without it, a save with more than your story limit (about $2.1M with every tier) may be cut back by the game.", "EXPERIMENTAL. Ligado, seu banco guarda até $2.000.000.000: o trainer aumenta o limite de uma faixa de banco que você tem nos dados do jogo. Desligar devolve os limites. Sem ele, um save com mais que o limite da história (cerca de $2,1 mi com todas as faixas) pode ser cortado pelo jogo.", "EXPERIMENTAL. Activado, tu banco guarda hasta $2.000.000.000: el trainer sube el límite de un nivel de banco que tienes en los datos del juego. Al desactivarlo vuelven los límites. Sin él, una partida con más que tu límite de la historia (unos $2,1 M con todos los niveles) puede recortarse."},
    {"money.tiers", "Unlock all story bank tiers", "Liberar faixas de banco da história", "Desbloquear niveles de banco de la historia"},
    {"money.tiers.d", "EXPERIMENTAL, PERMANENT: saved with your game. Gives you every story bank upgrade you are missing (about $2.1M of capacity in total) the way the game hands out items, without the endgame add-on. Save manually first.", "EXPERIMENTAL, PERMANENTE: fica no seu save. Dá todas as melhorias de banco da história que faltam (cerca de $2,1 mi de capacidade no total) do jeito que o jogo entrega itens, sem o adicional do fim do jogo. Salve manualmente antes.", "EXPERIMENTAL, PERMANENTE: queda en tu partida. Te da todas las mejoras de banco de la historia que te faltan (unos $2,1 M de capacidad en total) como el juego entrega objetos, sin el añadido del final. Guarda a mano antes."},
    {"money.repair", "Repair broken bank limit", "Reparar limite do banco", "Reparar límite del banco"},
    {"money.repair.d", "EXPERIMENTAL. If your save has the endgame bank add-on that breaks the limit (red ATM banner), removes it and pays any money that left the bank back in; for this session the broken limit also reads as normal. Save afterwards to keep the fix.", "EXPERIMENTAL. Se o save tem o adicional de banco do fim do jogo que quebra o limite (faixa vermelha no caixa), remove e devolve ao banco o dinheiro que saiu; nesta sessão o limite quebrado também volta ao normal. Salve depois para manter.", "EXPERIMENTAL. Si tu partida tiene el añadido de banco del final que rompe el límite (aviso rojo en el cajero), lo quita y devuelve al banco el dinero que salió; en esta sesión el límite roto también se ve normal. Guarda después para mantenerlo."},
    {"money.sec.more", "Transfers & extras", "Transferências e extras", "Transferencias y extras"},
    {"money.xfrom", "Transfer from", "Transferir de", "Transferir de"},
    {"money.xfrom.d", "Account the money leaves.", "Conta de onde o dinheiro sai.", "Cuenta de la que sale el dinero."},
    {"money.xto", "Transfer to", "Transferir para", "Transferir a"},
    {"money.xto.d", "Account the money goes into.", "Conta para onde o dinheiro vai.", "Cuenta a la que va el dinero."},
    {"money.xferv", "Transfer amount", "Quantia da transferência", "Cantidad a transferir"},
    {"money.xferv.d", "How much to move (at most what the source holds). Type the exact amount with the number keys and press Enter (Esc cancels, Ctrl+V pastes), or use Left/Right for common amounts.", "Quanto mover (no máximo o que a origem tem). Digite o valor exato com as teclas numéricas e aperte Enter (Esc cancela, Ctrl+V cola), ou use Esquerda/Direita para valores comuns.", "Cuánto mover (como mucho lo que tiene el origen). Escribe la cantidad exacta con las teclas numéricas y pulsa Enter (Esc cancela, Ctrl+V pega), o usa Izquierda/Derecha para cantidades comunes."},
    {"money.xfer", "Transfer", "Transferir", "Transferir"},
    {"money.xfer.d", "EXPERIMENTAL. Pays into the destination first through the game's own payment, then takes exactly what arrived out of the source. If the source can't be charged, the transfer is undone. Takes about 3 seconds. Limits apply: bank tiers, and the cash limit for cash and stash. Saved with your game.", "EXPERIMENTAL. Deposita primeiro no destino pelo pagamento do próprio jogo e depois tira da origem exatamente o que chegou. Se a origem não puder ser cobrada, a transferência é desfeita. Leva uns 3 segundos. Limites valem: faixas do banco e o limite de dinheiro para bolso e esconderijo. Fica no save.", "EXPERIMENTAL. Ingresa primero en el destino con el pago del propio juego y luego quita del origen exactamente lo que llegó. Si no se puede cobrar al origen, la transferencia se deshace. Tarda unos 3 segundos. Valen los límites: niveles del banco y el límite de efectivo para bolsillo y alijo. Queda en tu partida."},
    {"money.mail", "Sweep mailbox cash", "Recolher dinheiro das caixas de correio", "Recoger efectivo de los buzones"},
    {"money.mail.d", "EXPERIMENTAL. Moves the cash waiting in your mailbox drops into your bank (what does not fit goes to your pocket). Mailbox storage opens later in the story. Saved with your game.", "EXPERIMENTAL. Move o dinheiro esperando nas caixas de correio para o banco (o que não couber vai para o bolso). As caixas abrem mais adiante na história. Fica no save.", "EXPERIMENTAL. Mueve el efectivo que espera en tus buzones al banco (lo que no cabe va al bolsillo). Los buzones se abren más adelante en la historia. Queda en tu partida."},
    {"money.crypto", "Add 100 DacityCoin", "Adicionar 100 DacityCoin", "Añadir 100 DacityCoin"},
    {"money.crypto.d", "EXPERIMENTAL. Adds 100 DacityCoin crypto to your inventory the way the game hands out items. Saved with your game.", "EXPERIMENTAL. Adiciona 100 DacityCoin ao inventário do jeito que o jogo entrega itens. Fica no save.", "EXPERIMENTAL. Añade 100 DacityCoin a tu inventario como el juego entrega objetos. Queda en tu partida."},
    {"money.acct.cash", "Cash", "Dinheiro", "Efectivo"},
    {"money.acct.bank", "Bank", "Banco", "Banco"},
    {"money.acct.stash", "Stash", "Esconderijo", "Alijo"},
    {"money.stashv", "Set stash to", "Definir esconderijo para", "Fijar alijo en"},
    {"money.stashv.d", "The stash balance Set stash aims for. Type the exact amount with the number keys and press Enter (Esc cancels, Ctrl+V pastes), or use Left/Right for common amounts.", "O saldo do esconderijo que Definir esconderijo busca. Digite o valor exato com as teclas numéricas e aperte Enter (Esc cancela, Ctrl+V cola), ou use Esquerda/Direita para valores comuns.", "El saldo del alijo que busca Fijar alijo. Escribe la cantidad exacta con las teclas numéricas y pulsa Enter (Esc cancela, Ctrl+V pega), o usa Izquierda/Derecha para cantidades comunes."},
    {"money.stashset", "Set stash", "Definir esconderijo", "Fijar alijo"},
    {"money.stashset.d", "Makes your stash exactly the target through the game's own payments: money added goes to the safehouse first, lowering takes the difference out (experimental). Kept in your save: save manually first. You get a stash as the story goes on and it shares your cash limit, which also grows with the story, so only what fits goes in.", "Deixa o esconderijo exatamente no valor pelos pagamentos do próprio jogo: o que entra vai primeiro para o refúgio, diminuir tira a diferença (experimental). Fica no save: salve manualmente antes. O esconderijo aparece conforme a história avança e divide o limite de dinheiro, que também cresce com a história, então só entra o que cabe.", "Deja tu alijo exactamente en el valor con los pagos del propio juego: lo que entra va primero al piso franco, bajarlo quita la diferencia (experimental). Queda en tu partida: guarda a mano antes. El alijo llega al avanzar la historia y comparte tu límite de efectivo, que también crece con la historia, así que solo entra lo que cabe."},

    {"money.sec.shops", "Shops", "Lojas", "Tiendas"},
    {"money.free", "Free shopping", "Compras grátis", "Compras gratis"},
    {"money.free.d", "Every cash price in shops is zero while this is on. Prices come back when you switch it off.", "Todo preço em dinheiro nas lojas fica zero enquanto ligado. Os preços voltam ao desligar.", "Todos los precios en efectivo de las tiendas son cero mientras esté activo. Vuelven al desactivarlo."},
    {"money.sell", "Sell price multiplier", "Multiplicador de venda", "Multiplicador de venta"},
    {"money.sell.d", "Fences and shops pay this many times more for what you sell. Payouts still stop at your cash limit.", "Receptadores e lojas pagam essa quantidade de vezes mais pelo que você vende. O limite de dinheiro continua valendo.", "Peristas y tiendas pagan esas veces más por lo que vendes. El límite de efectivo sigue valiendo."},

    {"money.sec.items", "Items", "Itens", "Objetos"},
    {"pl.sec.items", "Items", "Itens", "Objetos"},
    {"pl.infitems", "Infinite items & consumables", "Itens e consumíveis infinitos", "Objetos y consumibles infinitos"},
    {"pl.infitems.d", "Zombix, Adrenaline, energy bars, first aid and trauma kits, lockpicks, lures and the other pocket items come back as soon as you use them. Only restores what you already carry; it never adds items you don't have. Your inventory is saved with the game.", "Zombix, Adrenalina, barras de energia, kits de primeiros socorros e trauma, gazuas, iscas e os outros itens de bolso voltam assim que você os usa. Só repõe o que você já carrega; nunca adiciona itens que você não tem. Seu inventário é salvo com o jogo.", "Zombix, Adrenalina, barritas, botiquines y kits de trauma, ganzúas, cebos y los demás objetos de bolsillo vuelven en cuanto los usas. Solo repone lo que ya llevas; nunca añade objetos que no tengas. Tu inventario se guarda con la partida."},
    {"money.items", "Give items", "Dar itens", "Dar objetos"},
    {"money.items.d", "Tools, kits, lures and consumables, added the way the game hands out items.", "Ferramentas, kits, iscas e consumíveis, adicionados do jeito que o jogo entrega itens.", "Herramientas, kits, cebos y consumibles, añadidos como el juego entrega objetos."},
    {"money.item.count", "Quantity", "Quantidade", "Cantidad"},
    {"money.item.count.d", "How many of the item you pick below are added.", "Quantos do item escolhido abaixo são adicionados.", "Cuántos del objeto que elijas abajo se añaden."},
    {"money.item.list", "Item", "Item", "Objeto"},
    {"money.item.list.d", "Pick an item to add it. Only what fits in your bag and pockets goes in.", "Escolha um item para adicioná-lo. Só entra o que cabe na bolsa e nos bolsos.", "Elige un objeto para añadirlo. Solo entra lo que cabe en tu bolsa y bolsillos."},
    {"money.cat.tool", "Tool", "Ferramenta", "Herramienta"},
    {"money.cat.kit", "Pocket kit", "Kit de bolso", "Kit de bolsillo"},
    {"money.cat.lure", "Fishing lure", "Isca de pesca", "Cebo de pesca"},
    {"money.cat.use", "Consumable", "Consumível", "Consumible"},

    {"money.msg.nostore", "Your inventory is not available right now.", "Seu inventário não está disponível agora.", "Tu inventario no está disponible ahora."},
    {"money.msg.added", "Added $%s (cash now $%s).", "Adicionado $%s (dinheiro agora $%s).", "Añadido $%s (efectivo ahora $%s)."},
    {"money.msg.full", "No cash went in: you are at your cash limit.", "Nenhum dinheiro entrou: você está no limite.", "No entró efectivo: estás en tu límite."},
    {"money.msg.same", "Your cash is already $%s.", "Seu dinheiro já é $%s.", "Tu efectivo ya es $%s."},
    {"money.msg.set", "Cash set to $%s.", "Dinheiro definido para $%s.", "Efectivo fijado en $%s."},
    {"money.msg.setpart", "Cash is now $%s: the rest did not fit under your cash limit.", "Dinheiro agora é $%s: o resto não coube no limite.", "El efectivo ahora es $%s: el resto no cupo en el límite."},
    {"money.msg.refused", "The game refused the change.", "O jogo recusou a mudança.", "El juego rechazó el cambio."},
    {"money.msg.takeoff", "Lowering cash is switched off for this session: the game took money from somewhere else.", "Diminuir o dinheiro foi desligado nesta sessão: o jogo tirou dinheiro de outro lugar.", "Bajar el efectivo se desactivó en esta sesión: el juego quitó dinero de otro sitio."},
    {"money.msg.acctsame", "It already holds $%s.", "Já tem $%s.", "Ya tiene $%s."},
    {"money.msg.bankset", "Bank set to $%s.", "Banco definido para $%s.", "Banco fijado en $%s."},
    {"money.msg.stashset", "Stash set to $%s.", "Esconderijo definido para $%s.", "Alijo fijado en $%s."},
    {"money.msg.bankfull", "Bank is now $%s: that is all your story limit allows.", "Banco agora é $%s: é o que o limite da história permite.", "El banco ahora es $%s: es lo que permite tu límite de la historia."},
    {"money.msg.stashfull", "Stash is now $%s: that is all that fits under your cash limit.", "Esconderijo agora é $%s: é o que cabe no limite de dinheiro.", "El alijo ahora es $%s: es lo que cabe en tu límite de efectivo."},
    {"money.msg.banknone", "Nothing was paid in: your bank account opens later in the story.", "Nada entrou: sua conta no banco abre mais adiante na história.", "No entró nada: tu cuenta del banco se abre más adelante en la historia."},
    {"money.msg.stashnone", "Nothing was paid in: you get a stash later in the story, or it is full.", "Nada entrou: o esconderijo vem mais adiante na história, ou está cheio.", "No entró nada: el alijo llega más adelante en la historia, o está lleno."},
    {"money.msg.setpart2", "Now $%s, not $%s: that is all the game allowed (limit or not enough found).", "Agora $%s, não $%s: foi o que o jogo permitiu (limite ou não encontrou o bastante).", "Ahora $%s, no $%s: es lo que permitió el juego (límite o no encontró suficiente)."},
    {"money.msg.banknotemptied", "The bank could not be emptied first (it shows $%s), so it was not raised.", "Não deu para esvaziar o banco antes (mostra $%s), então não foi aumentado.", "No se pudo vaciar el banco antes (muestra $%s), así que no se subió."},
    {"money.msg.nolimits", "The bank limit data cannot be read right now.", "Os dados de limite do banco não podem ser lidos agora.", "Los datos del límite del banco no se pueden leer ahora."},
    {"money.msg.notiers", "You own no bank tier yet: the bank opens later in the story.", "Você ainda não tem faixa de banco: o banco abre mais adiante na história.", "Aún no tienes nivel de banco: el banco se abre más adelante en la historia."},
    {"money.msg.capon", "Bank limit raised to $2,000,000,000 while this is on.", "Limite do banco em $2.000.000.000 enquanto ligado.", "Límite del banco en $2.000.000.000 mientras esté activo."},
    {"money.msg.capoff", "Bank limits put back.", "Limites do banco restaurados.", "Límites del banco restaurados."},
    {"money.msg.tiers", "%d bank tiers added, %d already owned. Capacity about $%s.", "%d faixas de banco adicionadas, %d já tinha. Capacidade cerca de $%s.", "%d niveles de banco añadidos, %d ya los tenías. Capacidad unos $%s."},
    {"money.msg.healthy", "No broken bank add-on found: your bank limit is fine.", "Nenhum adicional quebrado encontrado: o limite do banco está ok.", "No hay añadido roto: tu límite del banco está bien."},
    {"money.msg.repaired", "Broken bank add-on removed, money kept. Save to keep the fix.", "Adicional quebrado removido, dinheiro mantido. Salve para manter.", "Añadido roto quitado, dinero conservado. Guarda para mantenerlo."},
    {"money.msg.repairsan", "The broken limit reads as normal for this session; the add-on could not be removed.", "O limite quebrado está normal nesta sessão; o adicional não pôde ser removido.", "El límite roto se ve normal en esta sesión; el añadido no se pudo quitar."},
    {"money.msg.repairlost", "The add-on was removed but $%s could not be paid back into the bank. Load your last save if needed.", "O adicional saiu mas $%s não voltou para o banco. Carregue o último save se preciso.", "El añadido se quitó pero $%s no volvió al banco. Carga tu última partida si hace falta."},
    {"money.msg.crypto", "Added %lld DacityCoin (now %lld).", "Adicionado %lld DacityCoin (agora %lld).", "Añadido %lld DacityCoin (ahora %lld)."},
    {"money.msg.xsame", "Pick two different accounts and an amount.", "Escolha duas contas diferentes e uma quantia.", "Elige dos cuentas distintas y una cantidad."},
    {"money.msg.xempty", "The source account is empty.", "A conta de origem está vazia.", "La cuenta de origen está vacía."},
    {"money.msg.xfull", "Nothing arrived: the destination is full or not open yet. Nothing was taken.", "Nada chegou: o destino está cheio ou ainda não abriu. Nada foi tirado.", "No llegó nada: el destino está lleno o aún no se abre. No se quitó nada."},
    {"money.msg.xbusy", "Still moving money, wait a moment.", "Ainda movendo dinheiro, espere um instante.", "Aún se está moviendo dinero, espera un momento."},
    {"money.msg.xundone", "The game would not take the money out of the source, so the transfer was undone.", "O jogo não deixou tirar o dinheiro da origem, então a transferência foi desfeita.", "El juego no dejó sacar el dinero del origen, así que la transferencia se deshizo."},
    {"money.msg.xdone", "Moved $%s.", "Movido $%s.", "Movido $%s."},
    {"money.msg.xpart", "$%s arrived but only $%s left the source. Check your balances.", "$%s chegou mas só $%s saiu da origem. Confira os saldos.", "Llegaron $%s pero solo salieron $%s del origen. Revisa tus saldos."},
    {"money.msg.nomail", "No mailbox cash storage in this save yet.", "Ainda não há caixas de correio neste save.", "Aún no hay buzones en esta partida."},
    {"money.msg.mailempty", "No cash waiting in your mailbox drops.", "Nenhum dinheiro esperando nas caixas de correio.", "No hay efectivo esperando en tus buzones."},
    {"money.msg.swept", "Swept $%s from your mailbox drops.", "Recolhido $%s das caixas de correio.", "Recogido $%s de los buzones."},
    {"money.msg.earn", "Earnings bonus: +$%s.", "Bônus de ganhos: +$%s.", "Bono de ganancias: +$%s."},
    {"money.sec.econ", "Economy extras (experimental)", "Extras de economia (experimental)", "Extras de economía (experimental)"},
    {"money.nofees", "No fees", "Sem taxas", "Sin tarifas"},
    {"money.nofees.d", "EXPERIMENTAL. Service fees (the game's FEE_ prices, e.g. garage and grooming services) cost $0 while on; they come back when you switch it off. Shop items keep their price unless Free shopping is also on.", "EXPERIMENTAL. Taxas de serviço (os preços FEE_ do jogo, como garagem e barbearia) custam $0 enquanto ligado; voltam ao desligar. Itens de loja mantêm o preço, a não ser que Compras grátis também esteja ligado.", "EXPERIMENTAL. Las tarifas de servicios (los precios FEE_ del juego, como taller y peluquería) cuestan $0 mientras esté activo; vuelven al desactivarlo. Los artículos de tienda mantienen su precio salvo que Compras gratis también esté activo."},
    {"money.stack", "Uncap stack limits", "Remover limite de pilhas", "Quitar límite de pilas"},
    {"money.stack.d", "EXPERIMENTAL. Multiplies how many of each item fit in one bag or pocket stack (up to 999). Left/Right sets the multiplier. Money, keys, storage and story containers are left alone. Original limits come back when you switch it off; items above the old limit may be dropped or cut back by the game after that, and after a save/load if the game re-checks them.", "EXPERIMENTAL. Multiplica quantos de cada item cabem numa pilha da bolsa ou do bolso (até 999). Esquerda/Direita ajusta o multiplicador. Dinheiro, chaves, depósitos e contêineres da história não mudam. Os limites originais voltam ao desligar; itens acima do limite antigo podem ser descartados ou cortados pelo jogo depois disso, e após salvar/carregar se o jogo os rechecar.", "EXPERIMENTAL. Multiplica cuántos de cada objeto caben en una pila de la bolsa o del bolsillo (hasta 999). Izquierda/Derecha ajusta el multiplicador. Dinero, llaves, almacenes y contenedores de la historia no cambian. Los límites originales vuelven al desactivarlo; los objetos por encima del límite anterior pueden ser tirados o recortados por el juego después, y tras guardar/cargar si el juego los revisa."},
    {"money.sellall", "Sell all valuables & goods", "Vender todos os valores e mercadorias", "Vender todos los objetos de valor y mercancías"},
    {"money.sellall.d", "EXPERIMENTAL. Sells every carried valuable, commodity and fence good at its shop sell price (Sell price multiplier counts), anywhere on the map. Never sells money, keys, documents, weapons, clothing or mission items. Kept in your save: save manually first.", "EXPERIMENTAL. Vende todo valor, mercadoria e item de receptador que você carrega pelo preço de venda (o multiplicador de venda conta), em qualquer lugar do mapa. Nunca vende dinheiro, chaves, documentos, armas, roupas ou itens de missão. Fica no save: salve manualmente antes.", "EXPERIMENTAL. Vende cada objeto de valor, mercancía y artículo de perista que llevas a su precio de venta (cuenta el multiplicador de venta), en cualquier parte del mapa. Nunca vende dinero, llaves, documentos, armas, ropa ni objetos de misión. Queda en tu partida: guarda a mano antes."},
    {"money.ent", "Enterprises", "Empreendimentos", "Empresas"},
    {"money.ent.d", "EXPERIMENTAL. Your criminal businesses: pick one, then max its milestones, claim them or raise it to the top tier. Businesses open through the story; only story (single-player) ones are listed.", "EXPERIMENTAL. Seus negócios criminosos: escolha um e complete os marcos, resgate-os ou suba ao nível máximo. Os negócios abrem pela história; só os do modo história aparecem.", "EXPERIMENTAL. Tus negocios criminales: elige uno y completa sus hitos, recógelos o súbelo al nivel máximo. Los negocios se abren con la historia; solo se listan los del modo historia."},
    {"money.ent.refresh", "Scan enterprises", "Procurar empreendimentos", "Buscar empresas"},
    {"money.ent.refresh.d", "Reads the enterprises the game knows and fills the list below. Active ones come first.", "Lê os empreendimentos que o jogo conhece e preenche a lista abaixo. Os ativos vêm primeiro.", "Lee las empresas que conoce el juego y llena la lista de abajo. Las activas van primero."},
    {"money.ent.sel", "Selected", "Selecionado", "Seleccionada"},
    {"money.ent.sel.d", "The enterprise the actions below apply to.", "O empreendimento usado pelas ações abaixo.", "La empresa a la que se aplican las acciones de abajo."},
    {"money.ent.list", "Enterprise list", "Lista de empreendimentos", "Lista de empresas"},
    {"money.ent.list.d", "Pick an enterprise (scan first).", "Escolha um empreendimento (procure antes).", "Elige una empresa (busca antes)."},
    {"money.ent.active", "Active", "Ativo", "Activa"},
    {"money.ent.inactive", "Not active", "Inativo", "Inactiva"},
    {"money.ent.max", "Max milestones", "Completar marcos", "Completar hitos"},
    {"money.ent.max.d", "Registers and completes every milestone of the selected enterprise and unlocks their rewards. Kept in your save: save manually first. Inactive enterprises may ignore it.", "Registra e completa todos os marcos do empreendimento escolhido e libera as recompensas. Fica no save: salve manualmente antes. Empreendimentos inativos podem ignorar.", "Registra y completa todos los hitos de la empresa elegida y desbloquea sus recompensas. Queda en tu partida: guarda a mano antes. Las empresas inactivas pueden ignorarlo."},
    {"money.ent.claim", "Claim milestones", "Resgatar marcos", "Recoger hitos"},
    {"money.ent.claim.d", "Claims the milestones of the selected enterprise that are waiting and unlocks their rewards.", "Resgata os marcos pendentes do empreendimento escolhido e libera as recompensas.", "Recoge los hitos pendientes de la empresa elegida y desbloquea sus recompensas."},
    {"money.ent.tier", "Max tier", "Nível máximo", "Nivel máximo"},
    {"money.ent.tier.d", "Raises the selected enterprise through each of its tiers up to the highest. Kept in your save: save manually first.", "Sobe o empreendimento escolhido por cada nível até o mais alto. Fica no save: salve manualmente antes.", "Sube la empresa elegida por cada nivel hasta el más alto. Queda en tu partida: guarda a mano antes."},
    {"money.reloot", "Infinite re-loot nearby", "Saque infinito por perto", "Saqueo infinito cercano"},
    {"money.reloot.d", "EXPERIMENTAL. Every second, safes, stashes and bodies within 25 m that were already looted can be looted again.", "EXPERIMENTAL. A cada segundo, cofres, esconderijos e corpos a até 25 m que já foram saqueados podem ser saqueados de novo.", "EXPERIMENTAL. Cada segundo, las cajas fuertes, alijos y cuerpos a menos de 25 m que ya fueron saqueados se pueden saquear otra vez."},
    {"money.rich", "Rich NPC pockets", "NPCs com bolsos cheios", "PNJ con bolsillos llenos"},
    {"money.rich.d", "EXPERIMENTAL. People within 35 m carry $65,535 in cash (each person once), so robbing or looting them pays that.", "EXPERIMENTAL. Pessoas a até 35 m carregam $65.535 em dinheiro (cada uma uma vez), então roubá-las ou saqueá-las paga isso.", "EXPERIMENTAL. Las personas a menos de 35 m llevan $65.535 en efectivo (cada una una vez), así que robarlas o saquearlas paga eso."},
    {"money.msg.fees", "%d fee prices are now $0.", "%d taxas agora custam $0.", "%d tarifas ahora cuestan $0."},
    {"money.msg.stackon", "%d stack limits raised.", "%d limites de pilha aumentados.", "%d límites de pila aumentados."},
    {"money.msg.stackoff", "Stack limits restored.", "Limites de pilha restaurados.", "Límites de pila restaurados."},
    {"money.msg.sellnone", "You carry nothing that can be sold.", "Você não carrega nada que possa ser vendido.", "No llevas nada que se pueda vender."},
    {"money.msg.sold", "Sold %d stacks (%lld items) worth $%s.", "Vendidas %d pilhas (%lld itens) valendo $%s.", "Vendidas %d pilas (%lld objetos) por $%s."},
    {"money.msg.entlist", "%d active of %d enterprises.", "%d ativos de %d empreendimentos.", "%d activas de %d empresas."},
    {"money.msg.entpick", "Scan and pick an enterprise first.", "Procure e escolha um empreendimento antes.", "Busca y elige una empresa antes."},
    {"money.msg.entblocked", "That enterprise is online-only and is left alone.", "Esse empreendimento é só online e não é alterado.", "Esa empresa es solo online y no se toca."},
    {"money.msg.entnotiers", "That enterprise has no tiers.", "Esse empreendimento não tem níveis.", "Esa empresa no tiene niveles."},
    {"money.msg.entnoms", "That enterprise has no milestones.", "Esse empreendimento não tem marcos.", "Esa empresa no tiene hitos."},
    {"money.msg.enttier", "%d of %d tiers accepted.", "%d de %d níveis aceitos.", "%d de %d niveles aceptados."},
    {"money.msg.entmax", "Completed %d of %d milestones (%d rewards unlocked).", "Completados %d de %d marcos (%d recompensas liberadas).", "Completados %d de %d hitos (%d recompensas desbloqueadas)."},
    {"money.msg.entclaim", "Claimed %d of %d milestones (%d rewards unlocked).", "Resgatados %d de %d marcos (%d recompensas liberadas).", "Recogidos %d de %d hitos (%d recompensas desbloqueadas)."},
    {"money.msg.prices", "%d prices changed.", "%d preços alterados.", "%d precios cambiados."},
    {"money.msg.noprices", "The price list is not available right now.", "A lista de preços não está disponível agora.", "La lista de precios no está disponible ahora."},
    {"money.msg.gave", "Added %d x %s.", "Adicionado %d x %s.", "Añadido %d x %s."},
    {"money.msg.nogive", "Nothing was added: no room for %s.", "Nada foi adicionado: sem espaço para %s.", "No se añadió nada: no hay sitio para %s."},
};

// ---- item list (names from the game's item ids; hashes are joaat of the id) -------------
struct ItemDef { const char* id; const char* name; int cat; };   // cat: 0 tool, 1 kit, 2 lure, 3 consumable
const ItemDef kItems[] = {
    {"TOOL_LOCKPICK", "Lockpick", 0}, {"TOOL_CROWBAR", "Crowbar", 0}, {"TOOL_BOLT_CUTTERS", "Bolt cutters", 0},
    {"TOOL_SCREWDRIVER", "Screwdriver", 0}, {"TOOL_SLIM_JIM", "Slim jim", 0}, {"TOOL_SNAP_GUN", "Snap gun", 0},
    {"TOOL_CUTOFF_TOOL", "Cut-off tool", 0}, {"TOOL_CABLE_TIE", "Cable ties", 0}, {"TOOL_KEY_CLONER", "Key cloner", 0},
    {"TOOL_IMMOBILIZER_BYPASS", "Immobilizer bypass", 0}, {"TOOL_PLATE_CHANGER", "Plate changer", 0},
    {"TOOL_POLICE_SCANNER", "Police scanner", 0}, {"TOOL_RELAY_BOX", "Relay box", 0},
    {"TOOL_TRACKER_JAMMER", "Tracker jammer", 0}, {"TOOL_DYEPACK_JAMMER", "Dye pack jammer", 0},
    {"TOOL_USB_DRIVE", "USB drive", 0}, {"TOOL_PARACHUTE_BACKPACK", "Parachute", 0},
    {"CONSUMABLE_POCKET_FIRST_AID_KIT_001", "First aid kit", 1}, {"CONSUMABLE_POCKET_TRAUMA_KIT_001", "Trauma kit", 1},
    {"CONSUMABLE_POCKET_AMMO_BAG_001", "Ammo bag", 1}, {"CONSUMABLE_POCKET_EXPLOSIVES_BAG_001", "Explosives bag", 1},
    {"TOOL_LURE_FRESHWATER_SMALL_001", "Freshwater lure (small)", 2}, {"TOOL_LURE_FRESHWATER_MED_001", "Freshwater lure (medium)", 2},
    {"TOOL_LURE_FRESHWATER_SPECIAL_001", "Freshwater lure (special)", 2}, {"TOOL_LURE_SALTWATER_SMALL_001", "Saltwater lure (small)", 2},
    {"TOOL_LURE_SALTWATER_MED_001", "Saltwater lure (medium)", 2}, {"TOOL_LURE_SALTWATER_LARGE_001", "Saltwater lure (large)", 2},
    {"CONSUMABLE_POCKET_BULLSHARK_001", "Adrenaline", 3}, {"CONSUMABLE_POCKET_PILLS_001", "Zombix", 3},
    {"CONSUMABLE_POCKET_VET_PILLS_001", "Veterinary Pills", 3}, {"CONSUMABLE_POCKET_MANIFESTICK_001", "Vitality Manifestick", 3},
    {"CONSUMABLE_POCKET_MANIFESTICK_002", "Pure Manifestick", 3}, {"CONSUMABLE_POCKET_HEALTH_BAR_001", "Energy Bar", 3},
    {"CONSUMABLE_POCKET_PETSNACK_001", "Pet Snacks x10", 3}, {"CONSUMABLE_POCKET_VAPE_001", "Driip Vape", 3},
    {"CONSUMABLE_POCKET_CIGARETTES_001", "Cigarettes", 3}, {"CONSUMABLE_POCKET_CIGARS_001", "Macizo Cigar", 3},
};
const char* kCatKey[] = {"money.cat.tool", "money.cat.kit", "money.cat.lure", "money.cat.use"};

// ---- infinite items (Player tab) ----------------------------------------------------------------
// Keeps every item of kItems at the highest count seen while the toggle is on: use a Zombix, a
// first aid kit or a lockpick and it is given back a moment later through the game's own item
// give. Items you don't have are never added.
bool g_infItems = false;
std::unordered_map<uint32_t, int64_t> g_itemHigh;   // script thread only
uint64_t g_itemNext = 0;
bool g_infWasOn = false;
bool Give(uint32_t item, int64_t amount);
int64_t CountOf(uint32_t item);
void ItemsTick() {
  if (!g_infItems) { if (g_infWasOn) { g_itemHigh.clear(); g_infWasOn = false; } return; }
  const uint64_t now = NowMs();
  if (now < g_itemNext) return;
  g_itemNext = now + 1500;
  if (!g_infWasOn) { g_infWasOn = true; Log("money: infinite items on"); }
  int gives = 0;
  for (const ItemDef& d : kItems) {
    const uint32_t id = world::Joaat(d.id);
    const int64_t c = CountOf(id);
    if (c < 0) continue;
    int64_t& high = g_itemHigh[id];
    if (c >= high) { high = c; continue; }
    if (gives >= 4) continue;  // a few per tick: the game settles each give on its own
    const int64_t want = high - c;
    const bool ok = Give(id, want);
    gives++;
    Log("money: infinite items - %s %lld -> %lld, gave %lld back (%s)", d.name, (long long)c, (long long)high,
        (long long)want, ok ? "accepted" : "refused");
    if (!ok) high = c;  // full or refused: accept the new count instead of retrying forever
  }
}

// ---- state -------------------------------------------------------------------------------
const int64_t kAmounts[] = {1000, 5000, 10000, 25000, 50000, 100000, 250000, 500000, 1000000, 2500000, 5000000, 10000000};
int g_addAmt = 100000;     // Add cash amount (typeable row)
int g_cashTo = 100000;     // Set cash target (typeable row)
int g_itemCount = 1;
bool g_earn = false, g_free = false, g_sell = false;
int g_earnX = 2;
float g_sellX = 2.f;

std::atomic<int64_t> g_bal[kAccts];
std::atomic<bool> g_balOk{false};
bool g_takeBlocked = false;      // set when a removal touched bank/stash (never expected)
uint64_t g_ownUntil = 0;         // our own grants settle until then (earnings ignore them)

std::string Money(int64_t v) {
  char b[40];
  const bool neg = v < 0;
  uint64_t u = neg ? (uint64_t)(-v) : (uint64_t)v;
  std::string d = std::to_string(u), out;
  for (size_t i = 0; i < d.size(); i++) {
    if (i && (d.size() - i) % 3 == 0) out += ',';
    out += d[i];
  }
  snprintf(b, sizeof b, "%s%s", neg ? "-" : "", out.c_str());
  return b;
}

// ---- game functions (script thread) --------------------------------------------------------
uintptr_t GetterFn(int a) {
  const Getter& g = kGetters[a];
  uintptr_t outer = ent::Fn(g.name, g.rva, kGetterHead);
  if (!outer) return 0;
  // The outer getter must jump to its own tail (rel32 at +0x23), and the tail must be the right one.
  if (mem::RelTarget(outer + 0x22, 1, 5) != game::Rva(g.tail)) return 0;
  std::string tailName = std::string(g.name) + ".tail";
  return ent::Fn(tailName.c_str(), g.tail, g.tailProof) ? outer : 0;
}
uintptr_t GiveFn() { return ent::Fn("money.give", 0x11FC930, kGiveProof); }
uintptr_t TakeFn() { return ent::Fn("money.take", 0x2EC18F0, kTakeProof); }
bool Proven() { for (int a = 0; a < kAccts; a++) if (!GetterFn(a)) return false; return GiveFn() && TakeFn(); }

bool Read(int a, int64_t& out) {
  uintptr_t fn = GetterFn(a);
  uint64_t r = 0;
  if (!fn || !ent::LocalPlayer() || !ent::Call(fn, &r, {})) return false;
  out = (int64_t)r;
  return out >= 0 && out < (int64_t)1e13;
}
bool ReadAll(int64_t (&v)[kAccts]) {
  for (int a = 0; a < kAccts; a++) if (!Read(a, v[a])) return false;
  return true;
}
void Publish(const int64_t (&v)[kAccts]) {
  for (int a = 0; a < kAccts; a++) g_bal[a] = v[a];
  g_balOk = true;
}

uintptr_t ItemStore() {
  uintptr_t comp = ent::Component(ent::LocalPlayer(), ent::C::Inventory);
  return comp ? ent::RdPtr(comp + 0x18) : 0;
}
bool StatusOk(uint32_t st) { return st != ent::Rd<uint32_t>(game::Rva(kNullStatus), 0xFFFFFFFF) && st != 0xFFFFFFFF; }

// Pays `amount` of `item` into the inventory (the game decides where it fits).
bool Give(uint32_t item, int64_t amount) {
  uintptr_t fn = GiveFn(), store = ItemStore();
  if (!fn || !store || amount <= 0) return false;
  uint32_t status = 0xFFFFFFFF;
  uint8_t flags = 0;
  if (!ent::Invoke(fn, nullptr, store, &status, item, amount, kReasonGive, &flags)) return false;
  return StatusOk(status);
}
// Takes `amount` of cash out through the game's removal core.
bool Take(int64_t amount, uint32_t item = kCash) {
  uintptr_t fn = TakeFn(), store = ItemStore();
  if (!fn || !store || amount <= 0) return false;
  uint32_t status = 0xFFFFFFFF;
  uint8_t flags = kTakeFlags;
  if (!ent::Invoke(fn, nullptr, store, &status, item, amount, kTakeMode, kReasonTake, &flags, 0)) return false;
  return StatusOk(status);
}

// ---- paying into bank / stash ---------------------------------------------------------------
// The game's item give (0x11FC930) jumps to its core 0x2EC47E0, which does:
//   txn = alloc(store, reason, &flags, 0)                                  0x2EC2410
//   ok  = plan(store, item, amount, &places, policy = 0 -> item default, 0) 0x8F8C70
//   for each place: request(req, item, place.amount, &place, place.tag, 0, reason, &nullId, 0, 1)
//                   add(txn, req, flags); destroy(req)                     0x2EBA520 / 0x15A4F20 / 0xBFE920
//   if txn has ops (u32 +0x16C): commit(store, &status, &txn)              0xDAABA0
//   else txn->vtbl[3](txn, 1), status = refusal sentinel
// The planner's 5th argument picks where the money may go; when it is null the planner asks
// 0x3339ED0, which tail-jumps to 0x3338D40 = the container policy table lookup. Paying into the
// bank or the stash is the same core with the policy of that account's container, so the game
// itself decides what fits (account open, story limit). Nothing here writes a balance.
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
struct Piece { const char* name; uint32_t rva; uint32_t site; const char* proof; };
const Piece kPieces[] = {
    {"money.pay.alloc", 0x2EC2410, 0x37, "48 83 EC 28 89 D0 48 8D 54 24 27 44 88 02 41 89 C0 E8"},
    {"money.pay.plan", 0x8F8C70, 0x80, "41 57 41 56 41 54 56 57 55 53 48 81 EC 10 01 00 00 48 8B BC 24 78 01 00 00"},
    {"money.pay.request", 0x2EBA520, 0x109, "41 57 41 56 56 57 55 53 48 81 EC 48 01 00 00 44 8B 94 24 B0 01 00 00"},
    {"money.pay.add", 0x15A4F20, 0x118, "41 56 56 57 53 48 81 EC 18 02 00 00 48 8D 5C 24 30 48 89 CE"},
    {"money.pay.destroy", 0xBFE920, 0x120, "41 57 41 56 56 57 53 48 83 EC 20 48 8D 05 ?? ?? ?? ?? 48 89 CE 48 89 01"},
    {"money.pay.commit", 0xDAABA0, 0x152, "56 57 53 48 83 EC 20 48 89 D6 49 8B 10 48 8D 1D"},
    {"money.pay.free", 0x4D9C130, 0x1B1, "E9 1B 00 00 00 CC"},
};
enum { kAlloc, kPlan, kRequest, kAdd, kDestroy, kCommit, kFree, kPieceCount };
constexpr uint32_t kCore = 0x2EC47E0;
constexpr uint32_t kNullId = 0xABB6900;        // 16 bytes the core copies and passes by pointer
constexpr uint32_t kPolicyFn = 0x3338D40;      // container hash -> policy (entry + 8), 0 if none
constexpr const char* kPolicyProof = "56 48 8B 05 58 E8 87 07 48 85 C0 74 5D 0F B7 90 B8 00 00 00 48 85 D2 74 51 4C 8B 80 B0 00 00 00";
constexpr uint32_t kDefaultPolicyFn = 0x3339ED0;  // the planner's fallback (call at planner+0x39)
constexpr const char* kDefaultPolicyProof = "48 83 EC 28 48 85 D2 75 19 48 8B 05 C0 D6 87 07 89 CA 48 89 C1 E8";
// Account containers (order = the order the money is offered to them).
const uint32_t kBankBoxes[] = {0x545AA73A, 0x3CC9BCDC};
const uint32_t kStashBoxes[] = {0xA1768710};

uintptr_t g_pay[kPieceCount] = {};
uintptr_t g_policy = 0;
bool PayProven() {
  static int state = -1;
  if (state >= 0) return state == 1;
  if (!game::Base()) return false;
  uintptr_t core = ent::Fn("money.pay.core", kCore, kCoreProof);
  // The give entry must still jump into this core.
  bool ok = core && GiveFn() && mem::RelTarget(GiveFn() + 3, 2, 6) == core;
  for (int i = 0; ok && i < kPieceCount; i++) {
    const Piece& p = kPieces[i];
    g_pay[i] = ent::Fn(p.name, p.rva, p.proof);
    ok = g_pay[i] && mem::CallTarget(core + p.site) == g_pay[i];
  }
  ok = ok && mem::RelTarget(core + 0xCE, 4, 8) == game::Rva(kNullId) && mem::RelTarget(core + 0x159, 2, 6) == game::Rva(kNullStatus);
  // The planner's default policy comes from 0x3339ED0, which ends in a jump to the lookup we call.
  uintptr_t def = ent::Fn("money.pay.defpolicy", kDefaultPolicyFn, kDefaultPolicyProof);
  g_policy = ent::Fn("money.pay.policy", kPolicyFn, kPolicyProof);
  ok = ok && def && g_policy && mem::CallTarget(g_pay[kPlan] + 0x39) == def && mem::RelTarget(def + 0x58, 1, 5) == g_policy;
  state = ok ? 1 : 0;
  Log("money: bank/stash payment route %s", ok ? "proven" : "did not match - Set bank/Set stash stay off");
  return ok;
}

// Planner output: {u32 capacity, u32 count, place* data, inline room for 4 places}; place = 0x38 bytes
// {+0 ptr, +8 ptr, +0x20 i64 amount, +0x30 u32 tag}. Same shape the core builds on its stack.
struct alignas(16) Places {
  uint32_t cap = 4, count = 0;
  uint64_t data = 0;
  alignas(16) uint8_t inl[4 * 0x38] = {};
};
void FreePlaces(Places& v) {
  if (v.data && v.data != (uint64_t)v.inl) ent::Invoke(g_pay[kFree], nullptr, v.data);
  v.data = (uint64_t)v.inl;
  v.count = 0;
}

enum PayResult { kPayFailed = -1, kPayNothing = 0, kPaySent = 1 };
// Pays `amount` of cash into the first of `boxes` the game plans room for. kPayNothing = the game
// found no room (account not open yet, or full).
int PayInto(const uint32_t* boxes, int nBoxes, int64_t amount) {
  const uintptr_t store = ItemStore();
  if (!PayProven() || !store || amount <= 0) return kPayFailed;
  alignas(16) uint8_t nullId[16];
  if (!mem::Read(game::Rva(kNullId), nullId, 16)) return kPayFailed;
  for (int b = 0; b < nBoxes; b++) {
    uint64_t policy = 0;
    if (!ent::Invoke(g_policy, &policy, boxes[b]) || !ent::Ok(policy)) continue;
    Places v;
    v.data = (uint64_t)v.inl;
    uint64_t planned = 0;
    if (!ent::Invoke(g_pay[kPlan], &planned, store, kCash, amount, &v, policy, 0)) return kPayFailed;
    if (!(planned & 0xFF) || v.count == 0) { FreePlaces(v); continue; }
    uint64_t txn = 0;
    if (!ent::Invoke(g_pay[kAlloc], &txn, store, kReasonGive, 0, 0) || !ent::Ok(txn)) { FreePlaces(v); return kPayFailed; }
    const uint32_t n = std::min<uint32_t>(v.count, 64);
    for (uint32_t i = 0; i < n; i++) {
      const uintptr_t place = (uintptr_t)v.data + (uintptr_t)i * 0x38;
      const uint32_t tag = ent::Rd<uint32_t>(place + 0x30);
      const int64_t amt = ent::Rd<int64_t>(place + 0x20);
      if (!tag || !ent::Rd<uint64_t>(place) || !ent::Rd<uint64_t>(place + 8) || amt <= 0) continue;
      alignas(16) uint8_t req[0x400] = {};
      alignas(16) uint8_t id[16];
      std::memcpy(id, nullId, 16);
      const uint64_t a[10] = {(uint64_t)req, kCash, (uint64_t)amt, place, tag, 0, kReasonGive, (uint64_t)id, 0, 1};
      if (!ent::Call10(g_pay[kRequest], nullptr, a)) { Log("money: pay request faulted"); return kPayFailed; }
      ent::Invoke(g_pay[kAdd], nullptr, txn, req, 0);
      ent::Invoke(g_pay[kDestroy], nullptr, req);
    }
    FreePlaces(v);
    uint32_t status = 0xFFFFFFFF;
    if (ent::Rd<uint32_t>(txn + 0x16C)) {
      uint64_t slot = txn;
      if (!ent::Invoke(g_pay[kCommit], nullptr, store, &status, &slot)) return kPayFailed;
      Log("money: paid %lld into container %08X, status %08X", (long long)amount, boxes[b], status);
      return StatusOk(status) ? kPaySent : kPayNothing;
    }
    // Nothing was added: release the empty transaction the way the core does.
    const uintptr_t vt = ent::RdPtr(txn);
    const uintptr_t rel = vt ? ent::RdPtr(vt + 0x18) : 0;
    if (rel && game::InText(rel)) ent::Invoke(rel, nullptr, txn, 1);
    return kPayNothing;
  }
  return kPayNothing;
}

// ---- taking out of an account (EXPERIMENTAL) ------------------------------------------------
// The game's removal core 0x2EC18F0 has a multi-place path (taken when the 16 bytes at 0xABB6900
// are zero, which is not the usual case): removal planner 0x2EC22C0(store, item, amount, &places,
// policy = 0 -> item default via 0x3339ED0, 0); per place (0x38 B: +0/+8/+0x10/+0x18 non-null,
// +0x20 amount > 0, +0x30 tag) instance lookup 0x5416470([store+0x10], &place+0x10) must succeed,
// then an op {vtbl 0x66E4B30, +8 u32 arg8 (0), +0xC 0, +0x10 reason, +0x14 u8 0, +0x18 place id
// (16 B), +0x28 amount, +0x30 item}; one place -> 0x114A590(store, &status, &op, flags); several
// -> txn = 0x2EC2410(store, reason, flags, 0), 0x5B66D00(txn, &op, flags) each, then commit
// 0xDAABA0 or release. We drive that path ourselves with the account's container policy (the
// see docs/features/money.md). Reason 0x518E5C1C / flags 0x22 = what the game's
// removal wrapper 0x11FC840 passes for "set count".
constexpr const char* kTakeCoreProof =
    "41 57 41 56 41 55 41 54 56 57 55 53 48 81 EC 78 01 00 00 48 83 3D F5 4F CF 07 00 4C 8B A4 24 F0 "
    "01 00 00 8B AC 24 E8 01 00 00 44 8B 2D 5F B4 C7 07 4D 89 CE 44 89 C3 48 89 D6 48 89 CF 0F 84 E7 "
    "00 00 00 48 83 3D CD 4F CF 07 00 0F 84 D9 00 00 00 44 8B 8C 24 E0 01 00 00 4C 8D 05 B0 4F CF 07 "
    "48 89 F9 89 DA E8 66 E9 E6 FD 48 85 C0 0F 84 00 02 00 00 8B 0D 47 57 A3 06 4C 8D 84 24 84 00 00 "
    "00 4C 8D A4 24 88 00 00 00 48 89 FA 45 31 C9 49 89 C7 41 89 08 4C 89 E1 E8 03 7D 0E 02 4C 89 E1 "
    "4C 89 FA E8 58 3F 12 FF 4C 39 F0 7D 0C 49 89 C6 48 85 C0 0F 8E 38 03 00 00 81 FD BE FC 4A 64 0F "
    "85 44 01 00 00 89 D9 E8 94 17 00 00 31 C9 4C 8D 44 24 40 48 8D 15 56 B7 69 03 49 89 48 08 41 C7 "
    "40 10 BE FC 4A 64 41 C6 40 14 00 49 89 10 C4 C1 78 10 47 20 C4 C1 78 11 40 18 4D 89 70 28 41 89 "
    "58 30 41 89 40 34 49 89 48 38 48 8B 8C 24 F0 01 00 00 48 8D 5C 24 38 48 89 DA 44 8A 09 48 89 F9 "
    "E8 DB 17 00 00 E9 39 01 00 00 4C 8D BC 24 98 00 00 00 C5 F8 57 C0 4C 8D 8C 24 88 00 00 00 48 89 "
    "F9 89 DA 4D 89 F0 4D 89 7F F8 49 C7 47 F0 04 00 00 00 C5 F8 11 44 24 20 E8 73 08 00 00 84 C0 0F "
    "84 BC 03 00 00 8B 8C 24 8C 00 00 00 48 C7 44 24 38 00 00 00 00 48 85 C9 0F 84 A3 03 00 00 48 8B "
    "84 24 90 00 00 00 48 6B C9 38 31 D2 45 31 C0 83 7C 10 30 00 74 18 48 83 3C 10 00 41 0F 95 C2 48 "
    "83 7C 10 08 00 41 0F 95 C1 45 20 D1 EB 03 45 31 C9 48 83 7C 10 20 00 41 0F 9F C2 48 83 C2 38 45 "
    "20 CA 45 0F B6 CA 45 01 C8 48 39 D1 75 C1 41 83 F8 01 0F 86 A3 00 00 00 45 8A 04 24 48 89 F9 89 "
    "EA 45 31 C9 E8 37 09 00 00 48 89 44 24 38 48 85 C0 0F 84 2A 03 00 00 83 BC 24 8C 00 00 00 00 49 "
    "89 C6 75 7A E9 C5 01 00 00 8B 84 24 F8 01 00 00 4C 8D 44 24 40 48 8D 0D 24 30 82 03 41 89 40 08 "
    "41 C7 40 0C 00 00 00 00 41 89 68 10 41 C6 40 14 00 49 89 08 48 8B 84 24 F0 01 00 00 48 89 F9 C4 "
    "C1 78 10 47 20 C4 C1 78 11 40 18 4D 89 70 28 41 89 58 30 48 8D 5C 24 38 44 8A 08 48 89 DA E8 3D "
    "8A 28 FE 44 8B 2B 48 8D 8C 24 88 00 00 00 E8 FD 7B 0E 02 44 89 2E E9 C1 02 00 00 45 31 F6 81 FD "
    "BE FC 4A 64 0F 85 7C 01 00 00 BD 20 00 00 00 45 31 FF 45 31 E4 48 8B 84 24 90 00 00 00 83 7C 28 "
    "10 00 0F 84 FE 00 00 00 48 83 7C 28 E0 00 0F 84 F2 00 00 00 48 83 7C 28 E8 00 0F 84 E6 00 00 00 "
    "48 83 3C 28 00 0F 8E DB 00 00 00 48 83 7C 28 F0 00 0F 84 CF 00 00 00 48 83 7C 28 F8 00 0F 84 C3 "
    "00 00 00 48 8B 4F 10 48 8D 54 28 F0 E8 8F 48 55 02 48 85 C0 0F 84 AC 00 00 00 89 D9 E8 5F 15 00 "
    "00 48 8B 8C 24 90 00 00 00 4C 8D 05 20 B5 69 03 48 8B 14 29 4C 89 7C 24 48 C7 44 24 50 BE FC 4A "
    "64 C6 44 24 54 00 4C 89 44 24 40 C5 F8 10 44 29 F0 48 8D 4C 24 58 C5 F8 11 01 48 89 54 24 68 89 "
    "5C 24 70 89 44 24 74 4C 89 7C 24 78 4D 85 F6 74 1A 48 8B 84 24 F0 01 00 00 4C 89 F1 48 8D 54 24 "
    "40 44 8A 00 E8 A7 15 00 00 EB 3B 8B 05 CB 6E F4 03 ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 8B 04 C1 80 B8 "
    "08 00 00 00 00 75 05 E8 18 9D 71 02 48 89 F9 48 8D 54 24 34 4C 8D 44 24 40 45 31 C9 E8 5F 15 00 "
    "00 44 8B 6C 24 34 8B 84 24 8C 00 00 00 49 FF C4 48 83 C5 38 49 39 C4 0F 82 D8 FE FF FF 4C 8D BC "
    "24 98 00 00 00 4D 85 F6 0F 84 53 01 00 00 41 83 BE 6C 01 00 00 00 0F 84 37 01 00 00 4C 8D 44 24 "
    "38 48 89 F9 48 89 F2 E8 C4 8E EE FD E9 33 01 00 00 48 8D 8C 24 88 00 00 00 44 89 2E E8 6F 7A 0E "
    "02 E9 36 01 00 00 41 BC 20 00 00 00 45 31 FF 48 8B 84 24 90 00 00 00 42 83 7C 20 10 00 0F 84 C2 "
    "00 00 00 4A 83 7C 20 E0 00 0F 84 B6 00 00 00 4A 83 7C 20 E8 00 0F 84 AA 00 00 00 4A 83 3C 20 00 "
    "0F 8E 9F 00 00 00 4A 83 7C 20 F0 00 0F 84 93 00 00 00 4A 83 7C 20 F8 00 0F 84 87 00 00 00 48 8B "
    "4F 10 4A 8D 54 20 F0 E8 14 47 55 02 48 85 C0 74 74 48 8B 84 24 90 00 00 00 8B 94 24 F8 01 00 00 "
    "4C 8D 05 B9 2D 82 03 4A 8B 0C 20 89 54 24 48 C7 44 24 4C 00 00 00 00 89 6C 24 50 C6 44 24 54 00 "
    "4C 89 44 24 40 C4 A1 78 10 44 20 F0 48 8D 44 24 58 C5 F8 11 00 48 8B 84 24 F0 01 00 00 48 89 4C "
    "24 68 89 5C 24 70 4D 85 F6 75 36 44 8A 08 48 89 F9 48 8D 54 24 34 4C 8D 44 24 40 E8 C0 87 28 FE "
    "44 8B 6C 24 34 8B 84 24 8C 00 00 00 49 FF C7 49 83 C4 38 49 39 C7 0F 82 13 FF FF FF E9 BC FE FF "
    "FF 44 8A 00 4C 89 F1 48 8D 54 24 40 E8 FF 4E CA 02 EB D2 49 8B 06 4C 89 F1 BA 01 00 00 00 FF 50 "
    "18 44 89 2E C7 84 24 8C 00 00 00 00 00 00 00 48 8B 8C 24 90 00 00 00 49 39 CF 75 14 48 81 C4 78 "
    "01 00 00 5B 5D 5F 5E 41 5C 41 5D 41 5E 41 5F C3 48 85 C9 74 E7 E8 E6 A2 ED 01 EB E0";
const Piece kTakePieces[] = {
    {"money.take.plan", 0x2EC22C0, 0x158, "41 57 41 56 41 54 56 57 53 48 81 EC 08 01 00 00 4C 8B A4 24 68 01 00 00"},
    {"money.take.lookup", 0x5416470, 0x467, "48 83 3A 00 74 18 48 83 7A 08 00 49 89 D0 74 0E"},
    {"money.take.single", 0x114A590, 0x4DB, "E9 0B 00 00 00 CC"},
    {"money.take.txadd", 0x5B66D00, 0x50C, "E9 8B BC 21 FC CC"},
};
enum { kTPlan, kTLookup, kTSingle, kTAdd, kTakePieceCount };
constexpr uint32_t kTakeOpVtbl = 0x66E4B30;    // lea r8 at core+0x480
uintptr_t g_take[kTakePieceCount] = {};
bool TakeRouteProven() {
  static int state = -1;
  if (state >= 0) return state == 1;
  if (!game::Base() || !PayProven()) return false;
  uintptr_t core = ent::Fn("money.take.core", 0x2EC18F0, kTakeCoreProof);
  bool ok = core != 0;
  for (int i = 0; ok && i < kTakePieceCount; i++) {
    g_take[i] = ent::Fn(kTakePieces[i].name, kTakePieces[i].rva, kTakePieces[i].proof);
    ok = g_take[i] && mem::CallTarget(core + kTakePieces[i].site) == g_take[i];
  }
  ok = ok && mem::RelTarget(core + 0x480, 3, 7) == game::Rva(kTakeOpVtbl) && mem::CallTarget(core + 0x1E4) == g_pay[kAlloc] &&
       mem::CallTarget(core + 0x3E7) == g_pay[kCommit] && mem::CallTarget(core + 0x555) == g_pay[kFree] &&
       mem::CallTarget(g_take[kTPlan] + 0x38) == game::Rva(kDefaultPolicyFn);
  state = ok ? 1 : 0;
  Log("money: account removal route %s", ok ? "proven (bytes) - EXPERIMENTAL" : "did not match - lowering bank/stash stays off");
  return ok;
}

// Takes up to `amount` of cash out of the account's containers. Returns how much the game planned
// to take (the real change is measured by the caller), or -1 if the route could not run.
int64_t TakeFrom(const uint32_t* boxes, int nBoxes, int64_t amount) {
  const uintptr_t store = ItemStore();
  if (!TakeRouteProven() || !store || amount <= 0) return -1;
  const uintptr_t ctx = ent::RdPtr(store + 0x10);
  if (!ctx) return -1;
  int64_t planned = 0;
  for (int b = 0; b < nBoxes && planned < amount; b++) {
    uint64_t policy = 0;
    if (!ent::Invoke(g_policy, &policy, boxes[b]) || !ent::Ok(policy)) { Log("money: take - no policy for %08X", boxes[b]); continue; }
    Places v;
    v.data = (uint64_t)v.inl;
    uint64_t okPlan = 0;
    if (!ent::Invoke(g_take[kTPlan], &okPlan, store, kCash, amount - planned, &v, policy, 0)) return -1;
    struct Op { alignas(16) uint8_t b[0x80]; };
    std::vector<Op> ops;
    int64_t boxPlanned = 0;
    const uint32_t n = (okPlan & 0xFF) ? std::min<uint32_t>(v.count, 64) : 0;
    for (uint32_t i = 0; i < n; i++) {
      const uintptr_t place = (uintptr_t)v.data + (uintptr_t)i * 0x38;
      uint8_t pl[0x38];
      if (!mem::Read(place, pl, sizeof pl)) continue;
      uint64_t p0, p8, p10, p18; int64_t amt; uint32_t tag;
      std::memcpy(&p0, pl, 8); std::memcpy(&p8, pl + 8, 8); std::memcpy(&p10, pl + 0x10, 8); std::memcpy(&p18, pl + 0x18, 8);
      std::memcpy(&amt, pl + 0x20, 8); std::memcpy(&tag, pl + 0x30, 4);
      if (!tag || !p0 || !p8 || !p10 || !p18 || amt <= 0) continue;
      uint64_t inst = 0;
      if (!ent::Invoke(g_take[kTLookup], &inst, ctx, place + 0x10) || !inst) continue;
      Op op{};
      const uint64_t vt = game::Rva(kTakeOpVtbl);
      const uint32_t reason = kReasonTake;
      std::memcpy(op.b, &vt, 8);
      std::memcpy(op.b + 0x10, &reason, 4);
      std::memcpy(op.b + 0x18, pl + 0x10, 16);
      std::memcpy(op.b + 0x28, &amt, 8);
      std::memcpy(op.b + 0x30, &kCash, 4);
      ops.push_back(op);
      boxPlanned += amt;
    }
    FreePlaces(v);
    Log("money: take %lld from %08X - %u place(s) planned, %zu usable, $%lld", (long long)(amount - planned), boxes[b], n, ops.size(), (long long)boxPlanned);
    if (ops.empty()) continue;
    uint32_t status = 0xFFFFFFFF;
    if (ops.size() == 1) {
      if (!ent::Invoke(g_take[kTSingle], nullptr, store, &status, ops[0].b, kTakeFlags)) return -1;
    } else {
      uint64_t txn = 0;
      if (!ent::Invoke(g_pay[kAlloc], &txn, store, kReasonTake, kTakeFlags, 0) || !ent::Ok(txn)) return -1;
      for (auto& op : ops) ent::Invoke(g_take[kTAdd], nullptr, txn, op.b, kTakeFlags);
      if (ent::Rd<uint32_t>(txn + 0x16C)) {
        uint64_t slot = txn;
        if (!ent::Invoke(g_pay[kCommit], nullptr, store, &status, &slot)) return -1;
      } else {
        const uintptr_t vtp = ent::RdPtr(txn);
        const uintptr_t rel = vtp ? ent::RdPtr(vtp + 0x18) : 0;
        if (rel && game::InText(rel)) ent::Invoke(rel, nullptr, txn, 1);
      }
    }
    Log("money: take from %08X -> status %08X (%s)", boxes[b], status, StatusOk(status) ? "accepted" : "refused");
    if (StatusOk(status)) planned += boxPlanned;
  }
  return planned;
}

// ---- money record walker (used by the mailbox sweep) -------------------------------------------
// Balance getters end in 0xB1EF00(G, item, container): policy = 0x3338D40(container), then
// 0x2EB7360(G, policy, functor) calls back 0x2ECB9F0 for each container instance, which finds the
// item's record with 0x2EB6CA0([inst+8], u16 [inst+0x10], item, r8) and adds record+0x18 (i64).
// G = 0x50AB0D0(player id) (the call in every getter). We run the same walk with our own callback
// to collect those records, write record+0x18, and add the difference to the item's cached total
// (G+0x190 = the object the removal wrapper reads with 0xD15860: u32 group count at +0x30, groups
// at +0x40, 0x110 B per group = 16 control bytes + 16 slots {u32 item, ..., i64 total at +8}).
constexpr const char* kSumProof = "56 57 53 48 81 EC A0 00 00 00 48 89 CE 89 54 24 2C 48 C7 44 24 30 00 00 00 00 44 89 C7 8B 49 0C 48 8B 56 10 E8 47 A3 60 FF 85 C0 74 71 89 F9 E8 0C 9E 81 02 48 85 C0 74 65 48 8D 7C 24 47 48 83 E7 F0 74 11 48 8D 4C 24 2C 48 8D 54 24 30 48 89 0F 48 89 57 08 48 8D 0D 94 CA 3A 02 48 8D 5C 24 38 4C 8D 05 58 15 DB FF 48 8D 15 11 54 4E FF 48 89 4B 50 4C 89 43 58 48 89 53 60 48 89 F1 48 89 C2 49 89 D8 E8 D7 83 39 02";
constexpr const char* kSumCbProof = "56 48 83 EC 20 48 8B 01 48 89 CE 48 8B 4A 08 0F B7 52 10 45 89 C1 44 8B 00 E8 92 B2 FE FF 48 85 C0 74 0B 48 8B 40 18 48 8B 4E 08 48 01 01 B8 01 00 00 00";
struct Direct { uintptr_t sum, enumerate, finder, manager, destroy, resolver; } g_dw{};
bool DirectProven() {
  static int state = -1;
  if (state >= 0) return state == 1;
  if (!game::Base() || !PayProven()) return false;
  const uintptr_t sum = ent::Fn("money.dw.sum", 0xB1EF00, kSumProof);
  const uintptr_t cb = ent::Fn("money.dw.cb", 0x2ECB9F0, kSumCbProof);
  bool ok = sum && cb && GetterFn(kPocket);
  if (ok) {
    g_dw.sum = sum;
    g_dw.enumerate = mem::CallTarget(sum + 0x84);
    g_dw.manager = mem::RelTarget(sum + 0x61, 3, 7);
    g_dw.destroy = mem::RelTarget(sum + 0x68, 3, 7);
    g_dw.finder = mem::CallTarget(cb + 0x19);
    g_dw.resolver = mem::CallTarget(GetterFn(kPocket) + 0x16);
    ok = mem::RelTarget(sum + 0x55, 3, 7) == cb && mem::CallTarget(sum + 0x2F) == g_policy &&
         g_dw.enumerate == game::Rva(0x2EB7360) && g_dw.finder == game::Rva(0x2EB6CA0) &&
         g_dw.manager == game::Rva(0x8D04C0) && g_dw.destroy == game::Rva(0x4380) && g_dw.resolver == game::Rva(0x50AB0D0) &&
         mem::Match(g_dw.manager, "48 85 C9 74 08 C5 F8 10 02 C5 F8 11 01 C3") && mem::Match(g_dw.destroy, "C3");
  }
  state = ok ? 1 : 0;
  Log("money: record walker %s", ok ? "proven (bytes)" : "did not match - mailbox sweep stays off");
  return ok;
}

struct Collect { uint32_t item; uintptr_t finder; uintptr_t recs[32]; int n; };
Collect* g_collect = nullptr;
using FinderFn = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
// Called by the game's container walk for each instance (same shape as 0x2ECB9F0).
uint64_t __fastcall CollectCb(void* /*storage*/, uintptr_t inst, uint32_t extra) {
  Collect* c = g_collect;
  if (!c || !inst) return 1;
  const uint64_t items = *reinterpret_cast<uint64_t*>(inst + 8);
  const uint16_t count = *reinterpret_cast<uint16_t*>(inst + 0x10);
  const uint64_t rec = reinterpret_cast<FinderFn>(c->finder)(items, count, c->item, extra);
  if (rec && c->n < 32) c->recs[c->n++] = (uintptr_t)rec;
  return 1;
}

// Records holding `item` in the given containers of G.
bool Records(uintptr_t G, const uint32_t* boxes, int nBoxes, Collect& out) {
  out.item = kCash;
  out.finder = g_dw.finder;
  out.n = 0;
  for (int b = 0; b < nBoxes; b++) {
    uint64_t policy = 0;
    if (!ent::Invoke(g_policy, &policy, boxes[b]) || !ent::Ok(policy)) continue;
    // Functor as the game builds it: callable storage at align16(f + 0xF), invoke/manager/destroy at
    // f+0x50/+0x58/+0x60. Our storage is unused (the callback reads g_collect).
    alignas(16) uint8_t buf[0x90] = {};
    uint8_t* f = buf + 8;
    const uint64_t inv = (uint64_t)&CollectCb;
    std::memcpy(f + 0x50, &inv, 8);
    std::memcpy(f + 0x58, &g_dw.manager, 8);
    std::memcpy(f + 0x60, &g_dw.destroy, 8);
    g_collect = &out;
    const bool ok = ent::Invoke(g_dw.enumerate, nullptr, G, policy, f);
    g_collect = nullptr;
    if (!ok) return false;
  }
  return true;
}

// ---- targets -----------------------------------------------------------------------------------
// Every amount is a typeable Int row (menu core: digits, Enter, Esc, Ctrl+V); Left/Right jump
// between these common values.
const std::vector<int> kSetPresets = {0, 1000, 10000, 50000, 100000, 250000, 500000, 1000000, 2110000, 5000000,
                                      10000000, 25000000, 50000000, 100000000, 250000000, 500000000, 1000000000, 2000000000};
constexpr int kMaxAmount = 2000000000;
int g_bankTo = 1000000;
int g_stashTo = 100000;
int64_t Amount(int v) { return std::clamp<int64_t>(v, 0, kMaxAmount); }

// Balances read right after a payment can still show the old value (the game settles the
// transaction a moment later), so results are measured on a later tick.
void Later(uint64_t ms, std::function<void()> fn) {
  const uint64_t at = NowMs() + ms;
  struct Wait { static void Step(uint64_t at, std::function<void()> fn) {
    if (NowMs() >= at) { fn(); return; }
    script::Run([at, fn] { Step(at, fn); });
  } };
  script::Run([at, fn] { Wait::Step(at, fn); });
}
constexpr uint64_t kSettleMs = 1200;


// ---- actions --------------------------------------------------------------------------------
void AddCash() {
  int64_t before[kAccts];
  if (!ReadAll(before) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  const int64_t amount = Amount(g_addAmt);
  g_ownUntil = NowMs() + 2000 + kSettleMs;
  const bool ok = Give(kCash, amount);
  const int64_t was = before[kPocket];
  Later(kSettleMs, [ok, amount, was] {
    int64_t after[kAccts];
    if (!ReadAll(after)) { ui::NotifyKey(ok ? "common.done" : "money.msg.refused"); return; }
    Publish(after);
    const int64_t got = after[kPocket] - was;
    Log("money: add %lld -> %s, cash %lld -> %lld (read after %llums)", (long long)amount, ok ? "ok" : "refused", (long long)was,
        (long long)after[kPocket], (unsigned long long)kSettleMs);
    if (got > 0) ui::NotifyKey("money.msg.added", Money(got).c_str(), Money(after[kPocket]).c_str());
    else ui::NotifyKey(ok ? "money.msg.full" : "money.msg.refused");
  });
}

void ReportSet(int acct, int64_t cur, int64_t target, int64_t now) {
  const char* setKey = acct == kBank ? "money.msg.bankset" : acct == kStash ? "money.msg.stashset" : "money.msg.set";
  if (now == target) ui::NotifyKey(setKey, Money(target).c_str());
  else if (now != cur) ui::NotifyKey("money.msg.setpart2", Money(now).c_str(), Money(target).c_str());
  else ui::NotifyKey("money.msg.refused");
}

void SetCash() {
  const int64_t target = Amount(g_cashTo);
  int64_t before[kAccts];
  if (!ReadAll(before) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  const int64_t cash = before[kPocket];
  if (target == cash) { ui::NotifyKey("money.msg.same", Money(cash).c_str()); return; }
  g_ownUntil = NowMs() + 2000 + kSettleMs;
  bool ok;
  if (target > cash) {
    ok = Give(kCash, target - cash);
  } else {
    if (g_takeBlocked) { ui::NotifyKey("money.msg.takeoff"); return; }
    ok = Take(std::min<int64_t>(cash - target, cash));
  }
  const int64_t bank0 = before[kBank], stash0 = before[kStash];
  Later(kSettleMs, [ok, target, cash, bank0, stash0] {
    int64_t after[kAccts];
    if (!ReadAll(after)) { ui::NotifyKey(ok ? "common.done" : "money.msg.refused"); return; }
    Publish(after);
    Log("money: set %lld -> %s, cash %lld -> %lld, bank %lld -> %lld, stash %lld -> %lld", (long long)target, ok ? "ok" : "refused",
        (long long)cash, (long long)after[kPocket], (long long)bank0, (long long)after[kBank], (long long)stash0, (long long)after[kStash]);
    // A removal must only ever change the pocket. If the game took from bank or stash, stop offering it.
    if (target < cash && (after[kBank] < bank0 || after[kStash] < stash0)) {
      g_takeBlocked = true;
      Log("money: removal reached bank/stash - lowering cash disabled for this session");
      ui::NotifyKey("money.msg.takeoff");
      return;
    }
    if (after[kPocket] == target) ui::NotifyKey("money.msg.set", Money(target).c_str());
    else if (after[kPocket] != cash) ui::NotifyKey("money.msg.setpart", Money(after[kPocket]).c_str());
    else ui::NotifyKey(target > cash ? "money.msg.full" : "money.msg.refused");
  });
}

// Final measurement and message of Set bank / Set stash.
void FinishAccount(int acct, int64_t target, int64_t cur, int r, int64_t took, std::array<int64_t, kAccts> before) {
  const bool bank = acct == kBank;
  const char* name = bank ? "bank" : "stash";
  int64_t after[kAccts];
  if (!ReadAll(after)) { ui::NotifyKey(r == kPaySent ? "common.done" : "money.msg.refused"); return; }
  Publish(after);
  Log("money: set %s %lld -> r=%d (took %lld), %s %lld -> %lld, cash %lld -> %lld, %s %lld -> %lld", name, (long long)target, r,
      (long long)took, name, (long long)cur, (long long)after[acct], (long long)before[kPocket], (long long)after[kPocket],
      bank ? "stash" : "bank", (long long)before[bank ? kStash : kBank], (long long)after[bank ? kStash : kBank]);
  const int other = bank ? kStash : kBank;
  if (after[kPocket] != before[kPocket] || after[other] != before[other])
    Log("money: WARNING - set %s also changed another balance (see the line above)", name);
  if (after[acct] == target) ui::NotifyKey(bank ? "money.msg.bankset" : "money.msg.stashset", Money(target).c_str());
  else if (r == kPayFailed) ui::NotifyKey("money.msg.refused");
  else if (after[acct] == cur && cur == 0) ui::NotifyKey(bank ? "money.msg.banknone" : "money.msg.stashnone");
  else if (target > cur) ui::NotifyKey(bank ? "money.msg.bankfull" : "money.msg.stashfull", Money(after[acct]).c_str());
  else ui::NotifyKey("money.msg.setpart2", Money(after[acct]).c_str(), Money(target).c_str());
}

// Set bank / Set stash through the game's transactions:
//  * raise: pay the difference (bank holding money: take it all out first, then pay the new total,
//    if the new total does not arrive, the old balance is paid back);
//  * lower: take the difference out of the account's containers (experimental removal route).
// Every check is made a moment after the transaction (see Later).
void SetAccount(int acct) {
  const bool bank = acct == kBank;
  const uint32_t* boxes = bank ? kBankBoxes : kStashBoxes;
  const int nBoxes = bank ? 2 : 1;
  const int64_t target = Amount(bank ? g_bankTo : g_stashTo);
  std::array<int64_t, kAccts> before{};
  {
    int64_t v[kAccts];
    if (!ReadAll(v) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
    std::copy(std::begin(v), std::end(v), before.begin());
  }
  const int64_t cur = before[acct];
  if (target == cur) { ui::NotifyKey("money.msg.acctsame", Money(cur).c_str()); return; }
  g_ownUntil = NowMs() + 4000 + 3 * kSettleMs;
  if (target < cur) {
    const int64_t took = TakeFrom(boxes, nBoxes, cur - target);
    const int r = took < 0 ? kPayFailed : took > 0 ? kPaySent : kPayNothing;
    Later(kSettleMs, [=] { FinishAccount(acct, target, cur, r, took, before); });
  } else if (bank && cur > 0) {
    // Empty first, then pay the whole new total.
    const int64_t took = TakeFrom(boxes, nBoxes, cur);
    Later(kSettleMs, [=] {
      int64_t mid[kAccts];
      if (!ReadAll(mid)) { ui::NotifyKey("money.msg.refused"); return; }
      Log("money: bank raise - emptied: planned %lld, bank %lld -> %lld", (long long)took, (long long)cur, (long long)mid[kBank]);
      if (mid[kBank] != 0) {
        ui::NotifyKey("money.msg.banknotemptied", Money(mid[kBank]).c_str());
        Publish(mid);
        return;
      }
      const int r = PayInto(boxes, nBoxes, target);
      Later(kSettleMs, [=] {
        int64_t chk[kAccts];
        if (ReadAll(chk) && chk[kBank] == 0) {
          const int back = PayInto(boxes, nBoxes, cur);
          Log("money: bank raise - new total did not arrive, paid the old %lld back -> r=%d", (long long)cur, back);
          Later(kSettleMs, [=] { FinishAccount(acct, target, cur, r, took, before); });
          return;
        }
        FinishAccount(acct, target, cur, r, took, before);
      });
    });
  } else {
    const int r = PayInto(boxes, nBoxes, target - cur);
    Later(kSettleMs, [=] { FinishAccount(acct, target, cur, r, 0, before); });
  }
}

// ---- bank limit (EXPERIMENTAL) -------------------------------------------------------------------
// Game data, registry R = [image+0xABB75A0] (the same root 0x3338D40 and the planner read):
//  * currency records at [R+0x58] (u16 count at R+0x60), 0x68 B each, sorted by u32 id; cash's record
//    (0x7C407083) holds a limit list at +0x48 (u16 count at +0x50): 16-byte entries {i64 limit
//    (-1 = none), u32 key, ...}.
//  * container policies at [R+0xB0] (u16 at R+0xB8), 0x20 B sorted by container hash; the checking
//    bank's (0x545AA73A) entry lists u32 ids at +0x10 (u16 count +0x18). Each id is looked up in
//    [R+0x98] (u16 at R+0xA0, 0x20 B sorted); its +0x10 list (u16 count +0x18) of 8-byte pairs ends with
//    {u32 tier item, u32 limit key}.
// A bank tier counts when you own its item; the bank's capacity is the sum of the limits of the owned
// tiers.
constexpr uint32_t kRegistry = 0xABB75A0;
constexpr uint32_t kBadAddon = 0x11D299E8;     // the endgame add-on known to be faulty
constexpr uint32_t kCryptoItem = 0x0662F5F3;   // joaat("CURRENCY_CRYPTO_COIN_01")
const uint32_t kMailBoxes[] = {0x10CBEFEC, 0x809F0363, 0xF8A15633, 0xFC1A7563, 0x1BC8DA6F};

uintptr_t SortedFind(uintptr_t arr, uint32_t n, uint32_t stride, uint32_t key) {
  uint32_t lo = 0, hi = n;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2;
    const uint32_t k = ent::Rd<uint32_t>(arr + (uintptr_t)mid * stride, 0xFFFFFFFF);
    if (k < key) lo = mid + 1; else hi = mid;
  }
  return lo < n && ent::Rd<uint32_t>(arr + (uintptr_t)lo * stride) == key ? arr + (uintptr_t)lo * stride : 0;
}
struct Tier { uint32_t item, key; int entry; int64_t limit; bool owned; };
struct Limits { uintptr_t list = 0; int count = 0; std::vector<Tier> tiers; };

uintptr_t CountFn() { return ent::Fn("money.count", 0xB1EE10, "56 57 53 48 81 EC B0 00 00 00 48 C7 44 24 20 00 00 00 00 85 D2"); }
int64_t CountOf(uint32_t item) {
  uint64_t r = 0;
  const uintptr_t fn = CountFn(), store = ItemStore();
  if (!fn || !store || !ent::Invoke(fn, &r, store, item, 0)) return -1;
  return (int64_t)r;
}

bool ReadLimits(Limits& L) {
  const uintptr_t R = ent::RdPtr(game::Rva(kRegistry));
  if (!R) return false;
  const uintptr_t recs = ent::RdPtr(R + 0x58);
  const uint16_t nRec = ent::Rd<uint16_t>(R + 0x60);
  const uintptr_t cash = recs && nRec ? SortedFind(recs, nRec, 0x68, kCash) : 0;
  if (!cash) return false;
  L.list = ent::RdPtr(cash + 0x48);
  L.count = ent::Rd<uint16_t>(cash + 0x50);
  if (!L.list || L.count < 1 || L.count > 0x40) return false;
  const uintptr_t A = ent::RdPtr(R + 0xB0), B = ent::RdPtr(R + 0x98);
  const uint16_t nA = ent::Rd<uint16_t>(R + 0xB8), nB = ent::Rd<uint16_t>(R + 0xA0);
  const uintptr_t e = A && nA ? SortedFind(A, nA, 0x20, kBankBoxes[0]) : 0;
  if (!e || !B || !nB) return false;
  const uintptr_t ids = ent::RdPtr(e + 0x10);
  const uint16_t nIds = ent::Rd<uint16_t>(e + 0x18);
  if (!ids || nIds < 1 || nIds > 0x40) return false;
  for (uint16_t i = 0; i < nIds; i++) {
    const uintptr_t b = SortedFind(B, nB, 0x20, ent::Rd<uint32_t>(ids + i * 4));
    if (!b) continue;
    const uintptr_t pairs = ent::RdPtr(b + 0x10);
    const uint16_t nP = ent::Rd<uint16_t>(b + 0x18);
    if (!pairs || nP < 1 || nP > 0x10) continue;
    const uint32_t item = ent::Rd<uint32_t>(pairs + (nP - 1) * 8), key = ent::Rd<uint32_t>(pairs + (nP - 1) * 8 + 4);
    if (!item || !key) continue;
    bool dup = false;
    for (auto& t : L.tiers) dup |= t.item == item && t.key == key;
    if (dup) continue;
    Tier t{item, key, -1, 0, false};
    for (int k = 0; k < L.count; k++)
      if (ent::Rd<uint32_t>(L.list + k * 16 + 8) == key) { t.entry = k; t.limit = ent::Rd<int64_t>(L.list + k * 16); break; }
    t.owned = CountOf(item) > 0;
    L.tiers.push_back(t);
  }
  return true;
}

struct LimitPatch { uintptr_t at; int64_t orig, mine; };
std::vector<LimitPatch> g_limitPatches;
bool g_bankUnlim = false;
int64_t OrigLimit(uintptr_t at) {
  for (auto& p : g_limitPatches) if (p.at == at) return p.orig;
  return ent::Rd<int64_t>(at);
}
void PatchLimit(uintptr_t at, int64_t v) {
  for (auto& p : g_limitPatches) if (p.at == at) { p.mine = v; mem::Put<int64_t>(at, v); return; }
  g_limitPatches.push_back({at, ent::Rd<int64_t>(at), v});
  mem::Put<int64_t>(at, v);
}
void RestoreLimits() {
  int n = 0;
  for (auto& p : g_limitPatches)
    if (ent::Rd<int64_t>(p.at, p.mine + 1) == p.mine && mem::Put<int64_t>(p.at, p.orig)) n++;
  if (!g_limitPatches.empty()) Log("money: bank limit - restored %d of %zu limit entries", n, g_limitPatches.size());
  g_limitPatches.clear();
}
// Entries holding -1 (no limit) on a bank tier are the broken bank limit:
// while patched they read 0. Returns how many were sanitized.
int SanitizeLimits(const Limits& L) {
  int n = 0;
  for (auto& t : L.tiers) {
    if (t.entry < 0) continue;
    const uintptr_t at = L.list + t.entry * 16;
    if (OrigLimit(at) == -1) { PatchLimit(at, 0); n++; }
  }
  return n;
}
void ApplyBankCap(bool announce) {
  Limits L;
  if (!ReadLimits(L)) { Log("money: bank limit - limit data not readable"); if (announce) ui::NotifyKey("money.msg.nolimits"); return; }
  if (!g_bankUnlim) { RestoreLimits(); if (announce) ui::NotifyKey("money.msg.capoff"); return; }
  const int bad = SanitizeLimits(L);
  int chosen = -1;
  int64_t others = 0;
  for (int i = 0; i < (int)L.tiers.size(); i++) {
    const Tier& t = L.tiers[i];
    if (!t.owned || t.item == kBadAddon || t.entry < 0 || OrigLimit(L.list + t.entry * 16) == -1) continue;
    if (chosen < 0 || t.item == 0xD087F6E2 || t.key == 0x5A709045) {
      if (chosen >= 0) { const int64_t o = OrigLimit(L.list + L.tiers[chosen].entry * 16); if (o > 0) others += o; }
      chosen = i;
    } else {
      const int64_t o = OrigLimit(L.list + t.entry * 16);
      if (o > 0) others += o;
    }
  }
  if (chosen < 0) { Log("money: bank limit - no owned bank tier (%zu tiers known)", L.tiers.size()); if (announce) ui::NotifyKey("money.msg.notiers"); return; }
  const int64_t v = others < 2000000000 ? 2000000000 - others : 1000000000;
  PatchLimit(L.list + L.tiers[chosen].entry * 16, v);
  Log("money: bank limit ON - tier %08X (key %08X) %lld -> %lld, other tiers %lld, %d broken entr%s sanitized", L.tiers[chosen].item,
      L.tiers[chosen].key, (long long)OrigLimit(L.list + L.tiers[chosen].entry * 16), (long long)v, (long long)others, bad, bad == 1 ? "y" : "ies");
  if (announce) ui::NotifyKey("money.msg.capon");
}

void UnlockTiers() {
  Limits L;
  if (!ItemStore() || !ReadLimits(L)) { ui::NotifyKey("money.msg.nolimits"); return; }
  int given = 0, owned = 0, skipped = 0;
  int64_t cap = 0;
  for (auto& t : L.tiers) {
    const int64_t lim = t.entry >= 0 ? OrigLimit(L.list + t.entry * 16) : -2;
    if (t.item == kBadAddon || lim == -1 || t.entry < 0) { skipped++; Log("money: tiers - skip %08X (key %08X, limit %lld)", t.item, t.key, (long long)lim); continue; }
    if (t.owned) { owned++; cap += lim; continue; }
    const bool ok = Give(t.item, 1);
    Log("money: tiers - give %08X (key %08X, limit %lld) -> %s", t.item, t.key, (long long)lim, ok ? "accepted" : "refused");
    if (ok && CountOf(t.item) > 0) { given++; cap += lim; }
  }
  Log("money: tiers - %d given, %d already owned, %d skipped, capacity now about %lld", given, owned, skipped, (long long)cap);
  ui::NotifyKey("money.msg.tiers", given, owned, Money(cap).c_str());
  if (g_bankUnlim) ApplyBankCap(false);
}

void RepairBank() {
  Limits L;
  const bool lim = ReadLimits(L);
  const int bad = lim ? SanitizeLimits(L) : 0;
  const int64_t addon = CountOf(kBadAddon);
  int64_t before[kAccts], after[kAccts];
  if (!ReadAll(before) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  Log("money: repair - add-on %08X count %lld, %d broken limit entr%s sanitized", kBadAddon, (long long)addon, bad, bad == 1 ? "y" : "ies");
  if (addon <= 0) { ui::NotifyKey(bad ? "money.msg.repairsan" : "money.msg.healthy"); return; }
  g_ownUntil = NowMs() + 4000;
  const bool took = Take(addon, kBadAddon);
  if (!ReadAll(after)) { ui::NotifyKey("money.msg.refused"); return; }
  const int64_t left = CountOf(kBadAddon);
  const int64_t lost = before[kBank] - after[kBank];
  Log("money: repair - remove add-on -> %s, add-on now %lld, bank %lld -> %lld", took ? "accepted" : "refused", (long long)left,
      (long long)before[kBank], (long long)after[kBank]);
  if (lost > 0) {
    const int r = PayInto(kBankBoxes, 2, lost);
    int64_t fin[kAccts];
    if (ReadAll(fin)) { Publish(fin); Log("money: repair - re-credit %lld -> r=%d, bank now %lld", (long long)lost, r, (long long)fin[kBank]); }
    if (!ReadAll(fin) || fin[kBank] < before[kBank]) { ui::NotifyKey("money.msg.repairlost", Money(lost).c_str()); return; }
  } else {
    Publish(after);
  }
  ui::NotifyKey(left == 0 ? "money.msg.repaired" : "money.msg.repairsan");
}

// ---- crypto, transfers, mailbox (EXPERIMENTAL) ----------------------------------------------------
void AddCrypto() {
  if (!ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  const int64_t before = CountOf(kCryptoItem);
  const bool ok = Give(kCryptoItem, 100);
  const int64_t after = CountOf(kCryptoItem);
  Log("money: crypto +100 -> %s, coins %lld -> %lld", ok ? "accepted" : "refused", (long long)before, (long long)after);
  if (after > before) ui::NotifyKey("money.msg.crypto", (long long)(after - before), (long long)after);
  else ui::NotifyKey("money.msg.refused");
}

// Puts `amount` into account `to` (deposit first), then takes what arrived out of `from`.
int g_xferFrom = 0, g_xferTo = 1, g_xferAmt = 1000000;
bool Deposit(int acct, int64_t amount) {
  if (acct == kPocket) return Give(kCash, amount);
  return PayInto(acct == kBank ? kBankBoxes : kStashBoxes, acct == kBank ? 2 : 1, amount) == kPaySent;
}
bool Withdraw(int acct, int64_t amount) {
  if (acct == kPocket) return Take(amount);
  return TakeFrom(acct == kBank ? kBankBoxes : kStashBoxes, acct == kBank ? 2 : 1, amount) > 0;
}
// Payments settle a moment after the call, so every step reads the balances kSettleMs later: deposit,
// see what arrived, take that much from the source, check. If the source gives less, the difference
// is taken back out of the destination, so a transfer never creates money.
bool g_moving = false;         // a transfer or mailbox sweep is running (script thread)
uint64_t g_movingSince = 0;
bool StartMoving() {
  if (g_moving && NowMs() - g_movingSince < 15000) { ui::NotifyKey("money.msg.xbusy"); return false; }
  g_moving = true;
  g_movingSince = NowMs();
  g_ownUntil = NowMs() + 4000 + 4 * kSettleMs;
  return true;
}
using Balances = std::array<int64_t, kAccts>;
bool ReadBalances(Balances& b) {
  int64_t v[kAccts];
  if (!ReadAll(v)) return false;
  std::copy(std::begin(v), std::end(v), b.begin());
  return true;
}
void PublishBalances(const Balances& b) {
  int64_t v[kAccts];
  std::copy(b.begin(), b.end(), std::begin(v));
  Publish(v);
}
void FinishTransfer(int from, int to, int64_t got, int64_t out) {
  g_moving = false;
  if (out >= got) { ui::NotifyKey("money.msg.xdone", Money(got).c_str()); return; }
  // The source gave less than what arrived: take the rest back out of the destination.
  const int64_t extra = got - out;
  Balances m;
  if (!ReadBalances(m)) { ui::NotifyKey("money.msg.xpart", Money(got).c_str(), Money(out).c_str()); return; }
  g_moving = true;
  const bool back = Withdraw(to, extra);
  Later(kSettleMs, [=] {
    g_moving = false;
    Balances a;
    if (!ReadBalances(a)) { ui::NotifyKey("money.msg.xpart", Money(got).c_str(), Money(out).c_str()); return; }
    PublishBalances(a);
    const int64_t undone = m[to] - a[to];
    Log("money: transfer - %s gave only %lld of %lld, took %lld back from %s (%s)", kGetters[from].name, (long long)out,
        (long long)got, (long long)undone, kGetters[to].name, back ? "accepted" : "refused");
    if (undone < extra) ui::NotifyKey("money.msg.xpart", Money(got - std::max<int64_t>(0, undone)).c_str(), Money(out).c_str());
    else if (out > 0) ui::NotifyKey("money.msg.xdone", Money(out).c_str());
    else ui::NotifyKey("money.msg.xundone");
  });
}
void Transfer() {
  const int from = std::clamp(g_xferFrom, 0, 2), to = std::clamp(g_xferTo, 0, 2);
  const int64_t want = Amount(g_xferAmt);
  Balances b;
  if (!ReadBalances(b) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  if (from == to || want <= 0) { ui::NotifyKey("money.msg.xsame"); return; }
  if (from == kPocket && g_takeBlocked) { ui::NotifyKey("money.msg.takeoff"); return; }
  const int64_t amount = std::min(want, b[from]);
  if (amount <= 0) { ui::NotifyKey("money.msg.xempty"); return; }
  if (!StartMoving()) return;
  const bool dep = Deposit(to, amount);
  Later(kSettleMs, [=] {
    Balances m;
    if (!ReadBalances(m)) { g_moving = false; ui::NotifyKey("money.msg.refused"); return; }
    // Money you earned meanwhile is not part of the transfer.
    const int64_t got = std::min(amount, m[to] - b[to]);
    Log("money: transfer %s -> %s %lld: deposit %s, %lld arrived", kGetters[from].name, kGetters[to].name, (long long)amount,
        dep ? "accepted" : "refused", (long long)got);
    if (got <= 0) { g_moving = false; PublishBalances(m); ui::NotifyKey("money.msg.xfull"); return; }
    const bool wd = Withdraw(from, got);
    Later(kSettleMs, [=] {
      Balances a;
      if (!ReadBalances(a)) { g_moving = false; ui::NotifyKey("money.msg.refused"); return; }
      PublishBalances(a);
      const int64_t out = std::max<int64_t>(0, m[from] - a[from]);
      Log("money: transfer debit %lld from %s -> %s, %lld left it", (long long)got, kGetters[from].name, wd ? "accepted" : "refused",
          (long long)out);
      FinishTransfer(from, to, got, out);
    });
  });
}

void SweepMailbox() {
  int64_t b[kAccts];
  if (!ReadAll(b) || !ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
  const uintptr_t player = ent::LocalPlayer();
  uint64_t G = 0;
  if (!DirectProven() || !player || !ent::Invoke(g_dw.resolver, &G, ent::Id(player)) || !ent::Ok(G)) { ui::NotifyKey("money.msg.refused"); return; }
  Collect c{};
  int64_t waiting = 0;
  if (Records(G, kMailBoxes, (int)std::size(kMailBoxes), c))
    for (int i = 0; i < c.n; i++) waiting += std::max<int64_t>(0, ent::Rd<int64_t>(c.recs[i] + 0x18));
  Log("money: mailbox - %d record(s), $%lld waiting", c.n, (long long)waiting);
  if (c.n == 0) { ui::NotifyKey("money.msg.nomail"); return; }
  if (waiting <= 0) { ui::NotifyKey("money.msg.mailempty"); return; }
  if (!StartMoving()) return;
  // Deposit first (bank, then the rest as cash), then take what arrived out of the mailboxes. Each step
  // reads the balances after the payment has settled.
  Balances b0;
  std::copy(std::begin(b), std::end(b), b0.begin());
  auto finish = [waiting](int64_t got) {
    const int64_t took = got > 0 ? TakeFrom(kMailBoxes, (int)std::size(kMailBoxes), got) : 0;
    Log("money: mailbox - waiting %lld, deposited %lld, debit planned %lld", (long long)waiting, (long long)got, (long long)took);
    Later(kSettleMs, [got] {
      g_moving = false;
      Balances a;
      if (ReadBalances(a)) PublishBalances(a);
      if (got <= 0) ui::NotifyKey("money.msg.xfull");
      else ui::NotifyKey("money.msg.swept", Money(got).c_str());
    });
  };
  PayInto(kBankBoxes, 2, waiting);
  Later(kSettleMs, [=] {
    Balances m;
    if (!ReadBalances(m)) { g_moving = false; ui::NotifyKey("money.msg.refused"); return; }
    const int64_t inBank = std::clamp<int64_t>(m[kBank] - b0[kBank], 0, waiting);
    if (inBank >= waiting) { finish(inBank); return; }
    Give(kCash, waiting - inBank);
    Later(kSettleMs, [=] {
      Balances c2;
      const int64_t inCash = ReadBalances(c2) ? std::clamp<int64_t>(c2[kPocket] - m[kPocket], 0, waiting - inBank) : 0;
      finish(inBank + inCash);
    });
  });
}

// ---- game name table (EXPERIMENTAL) -----------------------------------------------------------
// T = [image+0x99FED10] (game code at 0x1E1CC6F reads it). u32 [T+0x10] & 0xFFFFFFF = group count
// (power of two, <= 0x100000), groups at [T+0x18], 0x110 B each: 16 control bytes (0x80 = empty) +
// 16 slots {u32 id, ..., char* name at +8}. Lookup: h2 = id & 0x7F, first group (id >> 7) & (n-1),
// linear probing. A name is only trusted if joaat(name) == id.
constexpr uint32_t kNameTab = 0x99FED10, kNameTabSite = 0x1E1CC6F;
uintptr_t NameTab() {
  static int st = -1;
  if (st < 0 && game::Base()) {
    const uintptr_t site = game::Rva(kNameTabSite);
    st = site && mem::Match(site, "48 8B 0D ?? ?? ?? ?? 69 41 10 70 05 00 00 3D 9B FF 63 00") &&
                 mem::RelTarget(site, 3, 7) == game::Rva(kNameTab) ? 1 : 0;
    Log("money: game name table %s", st ? "proven (bytes)" : "did not match - name-based tools stay off");
  }
  return st == 1 ? game::Rva(kNameTab) : 0;
}
uint32_t JoaatName(const char* s) {
  uint32_t h = 0;
  for (; *s && *s != '"'; ++s) {
    unsigned char c = (unsigned char)*s;
    if (c >= 'A' && c <= 'Z') c += 0x20; else if (c == '\\') c = '/';
    h += c; h += h << 10; h ^= h >> 6;
  }
  h += h << 3; h ^= h >> 11; h += h << 15;
  return h;
}
// Name of a game id (item, enterprise...), "" if unknown. Cached (script thread only).
const std::string& NameOf(uint32_t id) {
  static std::unordered_map<uint32_t, std::string> cache;
  static const std::string none;
  if (auto it = cache.find(id); it != cache.end()) return it->second;
  std::string out;
  const uintptr_t tab = NameTab(), T = tab ? ent::RdPtr(tab) : 0;
  const uint32_t n = T ? ent::Rd<uint32_t>(T + 0x10) & 0xFFFFFFF : 0;
  const uintptr_t groups = T ? ent::RdPtr(T + 0x18) : 0;
  if (!T || !groups || !n || (n & (n - 1)) || n > 0x100000) return none;   // not cached: table not ready yet
  const uint8_t h2 = id & 0x7F;
  uint32_t g = (id >> 7) & (n - 1);
  for (uint32_t probe = 0; probe < std::min<uint32_t>(n, 64) && out.empty(); probe++, g = (g + 1) & (n - 1)) {
    uint8_t grp[0x110];
    if (!mem::Read(groups + (uintptr_t)g * 0x110, grp, sizeof grp)) break;
    bool empty = false;
    for (int i = 0; i < 16; i++) {
      if (grp[i] == 0x80) empty = true;
      if (grp[i] != h2) continue;
      uint32_t key; std::memcpy(&key, grp + 0x10 + i * 16, 4);
      if (key != id) continue;
      uintptr_t name; std::memcpy(&name, grp + 0x18 + i * 16, 8);
      char buf[0x48] = {};
      if (!ent::Ok(name & ~(uintptr_t)3) || (!mem::Read(name, buf, 0x47) && !mem::Read(name, buf, 0x28))) break;
      buf[sizeof buf - 1] = 0;
      if (JoaatName(buf) == id) out = buf;
      break;
    }
    if (empty) break;
  }
  if (cache.size() > 20000) cache.clear();
  return cache[id] = std::move(out);
}
bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
bool Contains(const std::string& s, const char* p) { return s.find(p) != std::string::npos; }

// Ids never to touch (sorted table, 389 entries), used by no fees
// and stack uncap.
const uint32_t kNoTouch[] = {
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
    0xFBC312FD, 0xFD0FA52E, 0xFD8E278A, 0xFED5AB47, 0xFF7B17BC,
};
bool NoTouch(uint32_t id) { return std::binary_search(std::begin(kNoTouch), std::end(kNoTouch), id); }

// Item names kept away from stack changes.
bool StackExcluded(const std::string& n) {
  static const char* kPre[] = {"CURRENCY_", "BANK_", "CHARACTER", "BASE_", "SP_", "ROOT_", "PROPERTY_", "GARAGE_",
                               "STORED_", "WARDROBE", "WEAPON_CONTAINER", "PHONE_MOD_CONTAINER", "DEBUG_", "TEST_"};
  for (const char* p : kPre) if (StartsWith(n, p)) return true;
  if (StartsWith(n, "CONTAINER_") && !StartsWith(n, "CONTAINER_CARRIABLE_") && !StartsWith(n, "CONTAINER_LIFTABLE_")) return true;
  return Contains(n, "STORAGE");
}
// What sell-all may sell: valuables, commodities and fence goods only.
bool Sellable(uint32_t id, const std::string& n) {
  if (!id || id == kCash || n.empty() || StackExcluded(n)) return false;
  for (const char* w : {"MISSION", "QUEST", "STORY", "HEIST"}) if (Contains(n, w)) return false;
  for (const char* p : {"CURRENCY_", "KEY_", "KEYS_", "DOCUMENT_", "WEAPON", "GARMENT_"}) if (StartsWith(n, p)) return false;
  return StartsWith(n, "VALUABLE_") || StartsWith(n, "COMMODITY_") || StartsWith(n, "GOODS_");
}

// ---- price list -------------------------------------------------------------------------------
// Root P = [image+0xABB9AA8]. Buy records at P+0x30 (u16 count at P+0x38), sell records at
// P+0x60 (u16 count at P+0x68). Record: 0x28 bytes, u32 id (sorted), +0x18 options*, +0x20 u16 n.
// Option: 0x30 bytes, +0x10 prices*, +0x18 u16 n. Price: {u32 item, u32 amount}.
struct PricePatch { uintptr_t at; uint32_t orig, mine; };
struct PriceSet {
  std::vector<PricePatch> patches;
  uintptr_t root = 0, recs = 0;
} g_buyP, g_sellP, g_feeP;

// keep(id) limits the records used (no fees); empty = every record.
bool Collect(bool sell, std::vector<uintptr_t>& out, uintptr_t& root, uintptr_t& recs,
             const std::function<bool(uint32_t)>& keep = {}) {
  out.clear();
  root = ent::RdPtr(game::Rva(kPriceRoot));
  if (!root) return false;
  recs = ent::RdPtr(root + (sell ? 0x60 : 0x30));
  const uint32_t n = ent::Rd<uint16_t>(root + (sell ? 0x68 : 0x38));
  if (!recs || n == 0 || n > 0x8000) return false;
  std::vector<uint8_t> rec((size_t)n * 0x28);
  if (!mem::Read(recs, rec.data(), rec.size())) return false;
  uint32_t lastId = 0;
  for (uint32_t r = 0; r < n; r++) {
    const uint8_t* R = rec.data() + (size_t)r * 0x28;
    uint32_t id; std::memcpy(&id, R, 4);
    if (r && id < lastId) return false;          // the game binary-searches these: must be sorted
    lastId = id;
    if (keep && !keep(id)) continue;
    uintptr_t opts; std::memcpy(&opts, R + 0x18, 8);
    uint16_t nOpt; std::memcpy(&nOpt, R + 0x20, 2);
    if (!nOpt) continue;
    if (!ent::Ok(opts) || nOpt > 0x40) return false;
    uint8_t ob[0x40 * 0x30];
    if (!mem::Read(opts, ob, (size_t)nOpt * 0x30)) return false;
    for (uint32_t o = 0; o < nOpt; o++) {
      uintptr_t prices; std::memcpy(&prices, ob + o * 0x30 + 0x10, 8);
      uint16_t nPr; std::memcpy(&nPr, ob + o * 0x30 + 0x18, 2);
      if (!nPr) continue;
      if (!ent::Ok(prices) || nPr > 0x40) return false;
      uint32_t pb[0x40 * 2];
      if (!mem::Read(prices, pb, (size_t)nPr * 8)) return false;
      for (uint32_t k = 0; k < nPr; k++)
        if (pb[k * 2] == kCash) out.push_back(prices + (uintptr_t)k * 8 + 4);
    }
  }
  return true;
}

void Restore(PriceSet& s) {
  int n = 0;
  for (auto& p : s.patches) {
    // Only put back what is still ours: if the game rewrote the price, leave its value.
    if (ent::Rd<uint32_t>(p.at, p.mine + 1) == p.mine && mem::Put<uint32_t>(p.at, p.orig)) n++;
  }
  if (!s.patches.empty()) Log("money: restored %d of %zu prices", n, s.patches.size());
  s.patches.clear();
  s.root = s.recs = 0;
}

// (Re)applies a price change. value(orig) gives the new amount.
// `other` is a second patch set on the same list: originals it holds are used instead of its values.
int Apply(bool sell, PriceSet& s, const std::function<uint32_t(uint32_t)>& value,
          const std::function<bool(uint32_t)>& keep = {}, const PriceSet* other = nullptr) {
  std::vector<uintptr_t> at;
  uintptr_t root = 0, recs = 0;
  if (!Collect(sell, at, root, recs, keep)) return -1;
  // Keep originals of what we already hold, take fresh originals for the rest.
  std::vector<PricePatch> next;
  next.reserve(at.size());
  for (uintptr_t a : at) {
    uint32_t cur = ent::Rd<uint32_t>(a);
    uint32_t orig = cur;
    for (auto& p : s.patches) if (p.at == a && p.mine == cur) { orig = p.orig; break; }
    if (other) for (auto& p : other->patches) if (p.at == a && p.mine == cur) { orig = p.orig; break; }
    uint32_t mine = value(orig);
    if (mine != cur) mem::Put<uint32_t>(a, mine);
    next.push_back({a, orig, mine});
  }
  s.patches = std::move(next);
  s.root = root;
  s.recs = recs;
  return (int)s.patches.size();
}
// ---- no fees (EXPERIMENTAL) ----------------------------------------------------------------
// Buy-list records whose id is the joaat of a FEE_* name (looked up in the game name table), minus
// the never-touch list, get their cash prices set to 0. Reversible like free shopping.
bool g_noFees = false;
bool IsFee(uint32_t id) { return !NoTouch(id) && StartsWith(NameOf(id), "FEE_"); }

uint32_t Free(uint32_t) { return 0; }
uint32_t Sell(uint32_t o) { return (uint32_t)std::min<double>(std::floor(o * (double)std::clamp(g_sellX, 1.f, 20.f)), 2000000000.0); }

void SyncPrices(bool announce) {
  // Fees are taken off first and put back on last, so both sets keep the real originals.
  Restore(g_feeP);
  if (g_free) {
    int n = Apply(false, g_buyP, &Free);
    if (announce) n < 0 ? ui::NotifyKey("money.msg.noprices") : ui::NotifyKey("money.msg.prices", n);
  } else Restore(g_buyP);
  if (g_noFees) {
    int n = NameTab() ? Apply(false, g_feeP, &Free, &IsFee, &g_buyP) : -1;
    Log("money: no fees on - %d fee price(s) zeroed", n);
    if (announce) n < 0 ? ui::NotifyKey("money.msg.noprices") : ui::NotifyKey("money.msg.fees", n);
  }
  if (g_sell) {
    int n = Apply(true, g_sellP, &Sell);
    if (announce) n < 0 ? ui::NotifyKey("money.msg.noprices") : ui::NotifyKey("money.msg.prices", n);
  } else Restore(g_sellP);
}

// The game can reload its price list (new memory). Patches on the old list are forgotten.
void CheckReload(PriceSet& s, bool sell) {
  if (s.patches.empty()) return;
  uintptr_t root = ent::RdPtr(game::Rva(kPriceRoot));
  uintptr_t recs = root ? ent::RdPtr(root + (sell ? 0x60 : 0x30)) : 0;
  if (root == s.root && recs == s.recs) return;
  Log("money: price list reloaded - re-applying");
  s.patches.clear();
  s.root = s.recs = 0;
}

// ---- stack uncap (EXPERIMENTAL) -------------------------------------------------------------
// Item records of the registry R = [image+0xABB75A0]: [R+0x58], u16 count at R+0x60, 0x68 B each
// {u32 id, ..., +0x48 limits*, +0x50 u16 n}; limit entry 16 B {i64 limit, ...}. Each limit between 2
// and 998 becomes min(999, max(limit, round(limit * multiplier))). Cash, never-touch ids, unnamed
// items and the excluded name groups (currency, bank, property, storage, debug...) are left alone.
bool g_stack = false;
float g_stackX = 3.f;
struct StackPatch { uintptr_t at; int64_t orig, mine; };
std::vector<StackPatch> g_stackP;
uintptr_t g_stackRecs = 0;

void RestoreStacks() {
  int n = 0;
  for (auto& p : g_stackP)
    if (ent::Rd<int64_t>(p.at, p.mine + 1) == p.mine && mem::Put<int64_t>(p.at, p.orig)) n++;
  if (!g_stackP.empty()) Log("money: stack uncap off - restored %d of %zu stack limits", n, g_stackP.size());
  g_stackP.clear();
  g_stackRecs = 0;
}
int ApplyStacks() {
  if (!NameTab()) return -1;
  const uintptr_t R = ent::RdPtr(game::Rva(kRegistry));
  const uintptr_t recs = R ? ent::RdPtr(R + 0x58) : 0;
  const uint32_t n = R ? ent::Rd<uint16_t>(R + 0x60) : 0;
  if (!recs || !n) return -1;
  const double mult = std::clamp(g_stackX, 1.5f, 50.f);
  std::vector<StackPatch> next;
  for (uint32_t r = 0; r < n; r++) {
    const uintptr_t rec = recs + (uintptr_t)r * 0x68;
    const uint32_t id = ent::Rd<uint32_t>(rec);
    if (!id || id == kCash || NoTouch(id)) continue;
    const std::string& name = NameOf(id);
    if (name.empty() || StackExcluded(name)) continue;
    const uintptr_t list = ent::RdPtr(rec + 0x48);
    const uint32_t cnt = ent::Rd<uint16_t>(rec + 0x50);
    if (!list || !cnt || cnt > 0x40) continue;
    for (uint32_t k = 0; k < cnt; k++) {
      const uintptr_t at = list + (uintptr_t)k * 16;
      const int64_t cur = ent::Rd<int64_t>(at, -1);
      int64_t orig = cur;
      for (auto& p : g_stackP) if (p.at == at && p.mine == cur) { orig = p.orig; break; }
      if (orig < 2 || orig > 998) continue;
      const int64_t mine = std::min<int64_t>(999, std::max<int64_t>(orig, std::llround(orig * mult)));
      if (mine != cur && !mem::Put<int64_t>(at, mine)) continue;
      next.push_back({at, orig, mine});
    }
  }
  g_stackP = std::move(next);
  g_stackRecs = recs;
  Log("money: stack uncap on x%.1f - %zu stack limits raised", mult, g_stackP.size());
  return (int)g_stackP.size();
}
void SyncStacks(bool announce) {
  if (!g_stack) { RestoreStacks(); if (announce) ui::NotifyKey("money.msg.stackoff"); return; }
  const int n = ApplyStacks();
  if (announce) n < 0 ? ui::NotifyKey("common.unavailable") : ui::NotifyKey("money.msg.stackon", n);
}

// ---- sell all (EXPERIMENTAL) ---------------------------------------------------------------
// Carried stacks: S = [Component(player, 0x26) + 0x10]; u32 [S+0x60] & 0xFFFFFFF groups (<= 0x1000) at
// [S+0x68], 0x190 B each: 16 control bytes + 16 slots of 0x18 B (slot+0 = instance). Instance: +0x18 i64
// count, +0x30 parent instance, +0x38 -> u32 item at +8. Stacks inside a container of type 0x5D9DE759
// (or inside one that is) are skipped. Each sellable item (see Sellable) with a
// cash price in the sell list is removed through the game's removal core with the sale tags
// (0xA1212100 / 0x644AFCBE, flags 0), at most 48 items. The game is expected to pay; we
// measure the pocket after a moment and pay the expected value only if nothing arrived.
constexpr uint32_t kSellMode = 0xA1212100, kSellReason = 0x644AFCBE, kNoSellBox = 0x5D9DE759;
uint32_t ItemOfInst(uintptr_t inst) {
  const uintptr_t x = ent::RdPtr(inst + 0x38);
  return x ? ent::Rd<uint32_t>(x + 8) : 0;
}
// Cash sell price of an item (first cash price of its sell record), 0 if none.
uint32_t SellPrice(uint32_t item) {
  const uintptr_t root = ent::RdPtr(game::Rva(kPriceRoot));
  const uintptr_t recs = root ? ent::RdPtr(root + 0x60) : 0;
  const uint32_t n = root ? ent::Rd<uint16_t>(root + 0x68) : 0;
  if (!recs || !n || n > 0x8000) return 0;
  const uintptr_t rec = SortedFind(recs, n, 0x28, item);
  if (!rec) return 0;
  const uintptr_t opts = ent::RdPtr(rec + 0x18);
  const uint32_t nOpt = ent::Rd<uint16_t>(rec + 0x20);
  for (uint32_t o = 0; opts && o < nOpt && o < 0x40; o++) {
    const uintptr_t prices = ent::RdPtr(opts + o * 0x30 + 0x10);
    const uint32_t nPr = ent::Rd<uint16_t>(opts + o * 0x30 + 0x18);
    for (uint32_t k = 0; prices && k < nPr && k < 0x40; k++)
      if (ent::Rd<uint32_t>(prices + k * 8) == kCash) {
        const uint32_t v = ent::Rd<uint32_t>(prices + k * 8 + 4);
        if (v) return v;
      }
  }
  return 0;
}
bool TakeTagged(uint32_t item, int64_t amount, uint32_t mode, uint32_t reason, uint8_t flags) {
  uintptr_t fn = TakeFn(), store = ItemStore();
  if (!fn || !store || amount <= 0) return false;
  uint32_t status = 0xFFFFFFFF;
  if (!ent::Invoke(fn, nullptr, store, &status, item, amount, mode, reason, &flags, 0)) return false;
  return StatusOk(status);
}
void SellAll() {
  if (!NameTab()) { ui::NotifyKey("common.unavailable"); return; }
  const uintptr_t comp = ent::Component(ent::LocalPlayer(), ent::C::Inventory);
  const uintptr_t S = comp ? ent::RdPtr(comp + 0x10) : 0;
  const uint32_t ng = S ? ent::Rd<uint32_t>(S + 0x60) & 0xFFFFFFF : 0;
  const uintptr_t groups = S ? ent::RdPtr(S + 0x68) : 0;
  int64_t before[kAccts];
  if (!S || !groups || !ng || ng > 0x1000 || !ReadAll(before)) { ui::NotifyKey("money.msg.nostore"); return; }
  std::vector<std::pair<uint32_t, int64_t>> totals;   // item -> carried count
  for (uint32_t g = 0; g < ng; g++) {
    uint8_t grp[0x190];
    if (!mem::Read(groups + (uintptr_t)g * 0x190, grp, sizeof grp)) break;
    for (int i = 0; i < 16; i++) {
      if (grp[i] & 0x80) continue;
      uintptr_t inst; std::memcpy(&inst, grp + 0x10 + i * 0x18, 8);
      if (!ent::Ok(inst)) continue;
      const int64_t count = ent::Rd<int64_t>(inst + 0x18);
      const uint32_t item = ItemOfInst(inst);
      if (count <= 0 || count > 1000000000000ll || !item) continue;
      const uintptr_t parent = ent::RdPtr(inst + 0x30);
      if (parent) {
        if (ItemOfInst(parent) == kNoSellBox) continue;
        const uintptr_t gp = ent::RdPtr(parent + 0x30);
        if (gp && ItemOfInst(gp) == kNoSellBox) continue;
      }
      auto it = std::find_if(totals.begin(), totals.end(), [&](auto& t) { return t.first == item; });
      if (it == totals.end()) totals.push_back({item, count}); else it->second += count;
    }
  }
  struct Sale { uint32_t item; int64_t count; uint32_t price; };
  std::vector<Sale> sales;
  for (auto& [item, count] : totals) {
    if (!Sellable(item, NameOf(item))) continue;
    const uint32_t price = SellPrice(item);
    if (price) sales.push_back({item, count, price});
  }
  if (sales.empty()) { ui::NotifyKey("money.msg.sellnone"); Log("money: sell all - nothing sellable (%zu kinds carried)", totals.size()); return; }
  int sold = 0;
  int64_t items = 0, value = 0;
  g_ownUntil = NowMs() + 4000 + kSettleMs;
  for (size_t i = 0; i < sales.size() && i < 48; i++) {
    const Sale& s = sales[i];
    const bool ok = TakeTagged(s.item, s.count, kSellMode, kSellReason, 0);
    Log("money: sell all - %s x%lld at $%u -> %s", NameOf(s.item).c_str(), (long long)s.count, s.price, ok ? "removed" : "refused");
    if (!ok) continue;
    sold++; items += s.count; value += (int64_t)s.price * s.count;
  }
  const int64_t cash0 = before[kPocket];
  Later(kSettleMs, [sold, items, value, cash0] {
    int64_t now[kAccts];
    int64_t got = ReadAll(now) ? now[kPocket] - cash0 : 0;
    bool paid = false;
    if (sold > 0 && value > 0 && got <= 0) paid = Give(kCash, std::min<int64_t>(value, 2000000000));
    Log("money: sell all - %d stack(s), %lld item(s), value $%lld, game paid %lld%s", sold, (long long)items, (long long)value,
        (long long)got, paid ? ", trainer paid the value" : "");
    if (sold == 0) ui::NotifyKey("money.msg.refused");
    else ui::NotifyKey("money.msg.sold", sold, (long long)items, Money(value).c_str());
    int64_t v[kAccts];
    if (ReadAll(v)) Publish(v);
  });
}

// ---- enterprises (EXPERIMENTAL) ------------------------------------------------------------
// Definitions: game fn 0x2AF84B0 binary-searches u16 [0x7BD1B98] entries at [0x7BD1B90], 0xF0 B,
// sorted u32 id; milestones at +0xB0 (u16 n at +0xB8, 16 B, u32 id), tiers at +0xC0 (u16 n at +0xC8,
// 0x24 B, u32 id). Active ones: game fn 0x2ACE490 looks the id up in a swiss table (u32 groups at
// 0x7BD1C78, groups at [0x7BD1C80], 0xA10 B = 16 control bytes + 16 slots of 0xA0, u32 id first).
// Actions use these natives: register milestone 0x581750061E0C2116 (ent, ms), complete
// 0x1D7FBA4C5BE761AA (ent, ms, true), claim 0x468C4356AD8674E6 (ent, ms), unlock reward
// 0xF3DDB629AF1F6698 (ent, ms), set tier 0x77949F0967B23000 (ent, tier).
namespace EN {
constexpr uint64_t MS_REGISTER = 0x581750061E0C2116, MS_COMPLETE = 0x1D7FBA4C5BE761AA, MS_CLAIM = 0x468C4356AD8674E6,
                   MS_UNLOCK = 0xF3DDB629AF1F6698, SET_TIER = 0x77949F0967B23000;
}
struct EntGlobals { uintptr_t defN, defs, stN, stG; } g_eg{};
int EntProven() {
  static int st = -1;
  if (st >= 0 || !game::Base()) return st;
  const uintptr_t fd = game::Rva(0x2AF84B0), fs = game::Rva(0x2ACE490);
  bool ok = fd && fs &&
            mem::Match(fd, "56 0F B7 15 ?? ?? ?? ?? 48 85 D2 74 52 4C 8B 05 ?? ?? ?? ?? 41 B9 F0 00 00 00") &&
            mem::Match(fs, "56 57 8B 05 ?? ?? ?? ?? 48 85 C0 74 77 41 89 C8 48 8B 15 ?? ?? ?? ?? 41 89 C9 44 8D 50 FF 41 80 E0 7F");
  if (ok) {
    g_eg = {mem::RelTarget(fd + 1, 3, 7), mem::RelTarget(fd + 0xD, 3, 7), mem::RelTarget(fs + 2, 2, 6), mem::RelTarget(fs + 0x10, 3, 7)};
    ok = g_eg.defs == g_eg.defN - 8 && g_eg.stG == g_eg.stN + 8 && native::Has(EN::MS_REGISTER) && native::Has(EN::MS_COMPLETE) &&
         native::Has(EN::MS_CLAIM) && native::Has(EN::MS_UNLOCK) && native::Has(EN::SET_TIER);
  }
  st = ok ? 1 : 0;
  Log("money: enterprise data %s", ok ? "proven (bytes) - EXPERIMENTAL" : "did not match - enterprise tools stay off");
  return st;
}
bool EntActive(uint32_t id) {
  const uint32_t n = ent::Rd<uint32_t>(g_eg.stN);
  const uintptr_t groups = ent::RdPtr(g_eg.stG);
  if (!n || !groups || (n & (n - 1)) || n > 0x10000) return false;
  const uint8_t h2 = id & 0x7F;
  uint32_t g = (id >> 7) & (n - 1);
  for (uint32_t probe = 0; probe < n; probe++, g = (g + 1) & (n - 1)) {
    uint8_t ctrl[16];
    const uintptr_t grp = groups + (uintptr_t)g * 0xA10;
    if (!mem::Read(grp, ctrl, 16)) return false;
    bool empty = false;
    for (int i = 0; i < 16; i++) {
      if (ctrl[i] == h2 && ent::Rd<uint32_t>(grp + 0x10 + i * 0xA0) == id) return true;
      if (ctrl[i] & 0x80) empty = true;
    }
    if (empty) return false;
  }
  return false;
}
struct Enterprise { uint32_t id; uintptr_t def; bool active; std::string name; };
std::mutex g_entMx;
std::vector<Enterprise> g_ents;   // guarded by g_entMx
int g_entGen = 0;
uint32_t g_entSel = 0;
bool EntBlocked(const std::string& n) {
  for (const char* w : {"MP_", "NET_", "ONLINE_", "MULTIPLAYER", "DLC_", "BONUS_", "ULTIMATE"}) if (Contains(n, w)) return true;
  return false;
}
void RefreshEnterprises() {
  if (EntProven() != 1) { ui::NotifyKey("common.unavailable"); return; }
  const uint32_t n = ent::Rd<uint16_t>(g_eg.defN);
  const uintptr_t defs = ent::RdPtr(g_eg.defs);
  std::vector<Enterprise> v;
  int active = 0;
  for (uint32_t i = 0; defs && i < n && i < 0x400; i++) {
    const uintptr_t d = defs + (uintptr_t)i * 0xF0;
    const uint32_t id = ent::Rd<uint32_t>(d);
    if (!id) continue;
    std::string name = NameOf(id);
    if (!name.empty() && EntBlocked(name)) continue;
    const bool act = EntActive(id);
    active += act;
    if (name.empty()) { char b[24]; std::snprintf(b, sizeof b, "Enterprise %08X", id); name = b; }
    v.push_back({id, d, act, name});
  }
  std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.active > b.active; });
  Log("money: enterprises - %u defined, %zu listed, %d active", n, v.size(), active);
  {
    std::lock_guard<std::mutex> l(g_entMx);
    g_ents = std::move(v);
    g_entGen++;
  }
  ui::NotifyKey("money.msg.entlist", active, (int)n);
}
const std::vector<ui::ListEntry>& EntList() {
  static std::vector<ui::ListEntry> v;
  static int gen = -1;
  std::lock_guard<std::mutex> l(g_entMx);
  if (gen != g_entGen) {
    gen = g_entGen;
    v.clear();
    for (auto& e : g_ents) {
      char b[16]; std::snprintf(b, sizeof b, "%08X", e.id);
      v.push_back({e.name, e.active ? i18n::T("money.ent.active") : i18n::T("money.ent.inactive"), b, e.id});
    }
  }
  return v;
}
bool EntDef(uint32_t id, uintptr_t& def) {
  const uint32_t n = ent::Rd<uint16_t>(g_eg.defN);
  const uintptr_t defs = ent::RdPtr(g_eg.defs);
  def = defs && n ? SortedFind(defs, n, 0xF0, id) : 0;
  return def != 0;
}
std::vector<uint32_t> EntIds(uintptr_t def, uint32_t listOff, uint32_t stride, uint32_t maxN) {
  std::vector<uint32_t> out;
  const uintptr_t list = ent::RdPtr(def + listOff);
  const uint32_t n = ent::Rd<uint16_t>(def + listOff + 8);
  for (uint32_t i = 0; list && i < n && i < maxN; i++)
    if (uint32_t id = ent::Rd<uint32_t>(list + (uintptr_t)i * stride)) out.push_back(id);
  return out;
}
// what: 0 max milestones, 1 claim, 2 max tier.
void EntAction(int what) {
  const uint32_t id = g_entSel;
  uintptr_t def = 0;
  if (EntProven() != 1) { ui::NotifyKey("common.unavailable"); return; }
  if (!id || !EntDef(id, def)) { ui::NotifyKey("money.msg.entpick"); return; }
  const std::string& nm = NameOf(id);
  if (!nm.empty() && EntBlocked(nm)) { ui::NotifyKey("money.msg.entblocked"); return; }
  if (what == 2) {
    const auto tiers = EntIds(def, 0xC0, 0x24, 0xFF);
    if (tiers.empty()) { ui::NotifyKey("money.msg.entnotiers"); return; }
    int ok = 0;
    for (uint32_t t : tiers) ok += native::Call<bool>(EN::SET_TIER, (int)id, (int)t) ? 1 : 0;
    Log("money: enterprise %08X - set %zu tier(s) in order, %d accepted", id, tiers.size(), ok);
    ui::NotifyKey(ok ? "money.msg.enttier" : "money.msg.refused", ok, (int)tiers.size());
    return;
  }
  const auto ms = EntIds(def, 0xB0, 0x10, 0x3F);
  if (ms.empty()) { ui::NotifyKey("money.msg.entnoms"); return; }
  int a = 0, b = 0, c = 0;
  for (uint32_t m : ms) {
    if (what == 0) {
      a += native::Call<bool>(EN::MS_REGISTER, (int)id, (int)m) ? 1 : 0;
      b += native::Call<bool>(EN::MS_COMPLETE, (int)id, (int)m, true) ? 1 : 0;
    } else {
      b += native::Call<bool>(EN::MS_CLAIM, (int)id, (int)m) ? 1 : 0;
    }
    c += native::Call<bool>(EN::MS_UNLOCK, (int)id, (int)m) ? 1 : 0;
  }
  Log("money: enterprise %08X %s - %zu milestone(s): registered %d, %s %d, unlocked %d", id, what == 0 ? "max" : "claim",
      ms.size(), a, what == 0 ? "completed" : "claimed", b, c);
  ui::NotifyKey(what == 0 ? "money.msg.entmax" : "money.msg.entclaim", b, (int)ms.size(), c);
}

// ---- world pools: re-loot and rich NPC pockets (EXPERIMENTAL) ------------------------------
// Pool {+0 items, +8 u32 stride, +0xC u32 count, +0x28 u32 flags[], +0x30 mask}, slot live
// when (flags & mask) == mask. Objects: [image+0xABBE7E0] (game code at 0x88AEBE), peds: [image+0xABB6918]
// (game code at 0x14CB). Entity position at +0x70 {x, y, z, i16 dx, i16 dy} (x += dx*32, y += dy*32).
// Entity -> script handle: game fn 0x2A6520(entity, &handle, 2).
constexpr uint32_t kObjPool = 0xABBE7E0, kObjPoolSite = 0x88AEBE, kPedPool = 0xABB6918, kPedPoolSite = 0x14CB, kGuidFn = 0x2A6520;
constexpr const char* kGuidProof =
    "41 56 56 57 53 48 83 EC 38 C5 F8 57 C0 48 89 D6 48 89 CF C5 F8 29 44 24 20 41 83 F8 02 74 20 41 83 F8 01 75 1E 48 89 F9";
constexpr uint64_t kSetLooted = 0x700167729430A0C2;   // (entity, bool looted)
constexpr uint64_t kSetPedCash = 0x797B3E4A563769F1;  // (ped, int amount)
constexpr const char* kSetLootedProof =
    "56 57 48 83 EC 38 83 79 10 00 48 89 CE 78 39 48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? 48 8B 06 48 8D 4C 24 20 C5 F8 10 00 83 78 10 00 0F 95 C2 C5 F8 29 01 E8";
constexpr const char* kSetPedCashProof =
    "56 48 83 EC 30 83 79 10 00 48 89 CE 78 51 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 06 8B 70 10 48 8B 08 48 8B 40 08 48 89 4C 24 20 "
    "48 89 44 24 28 48 85 C9 74 0F 48 8D 4C 24 20 E8 ?? ?? ?? ?? 48 89 C1 EB 02 31 C9 89 F2 E8";
uintptr_t g_guid = 0;
int WorldProven() {
  static int st = -1;
  if (st >= 0 || !game::Base()) return st;
  const uintptr_t os = game::Rva(kObjPoolSite), ps = game::Rva(kPedPoolSite);
  g_guid = ent::Fn("money.guid", kGuidFn, kGuidProof);
  const bool ok = g_guid && os && ps &&
                  mem::Match(os, "48 8B 05 ?? ?? ?? ?? 48 85 C0 74 14 8B 48 0C 8B 40 10 48 C1 E1 20") &&
                  mem::RelTarget(os, 3, 7) == game::Rva(kObjPool) &&
                  mem::Match(ps, "48 8B 05 ?? ?? ?? ?? 89 CA 81 E2 FF FF 01 00 4C 8B 40 28 45 8B 04 90 C4") &&
                  mem::RelTarget(ps, 3, 7) == game::Rva(kPedPool);
  const bool loot = ok && native::Proven(kSetLooted, kSetLootedProof);
  const bool cash = ok && native::Proven(kSetPedCash, kSetPedCashProof);
  st = (loot ? 1 : 0) | (cash ? 2 : 0);
  Log("money: world pools %s, re-loot native %s, NPC cash native %s", ok ? "proven" : "NOT proven", loot ? "proven" : "NOT proven",
      cash ? "proven" : "NOT proven");
  return st;
}
bool PosOf(uintptr_t e, Vec3& out) {
  uint8_t b[16];
  if (!mem::Read(e + 0x70, b, sizeof b)) return false;
  float x, y, z; int16_t dx, dy;
  std::memcpy(&x, b, 4); std::memcpy(&y, b + 4, 4); std::memcpy(&z, b + 8, 4);
  std::memcpy(&dx, b + 12, 2); std::memcpy(&dy, b + 14, 2);
  out = Vec3{x + dx * 32.f, y + dy * 32.f, z};
  return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z) && std::fabs(out.x) < 30000.f && std::fabs(out.y) < 30000.f;
}
// Entities of a pool within `radius` of p, at most maxN, skipping `skip`.
std::vector<uintptr_t> Near(uint32_t poolRva, uint32_t maxSlots, const Vec3& p, float radius, uintptr_t skip, size_t maxN,
                            const std::function<bool(uintptr_t)>& want) {
  std::vector<uintptr_t> out;
  const uintptr_t pool = ent::RdPtr(game::Rva(poolRva));
  if (!pool) return out;
  const uintptr_t items = ent::RdPtr(pool), flags = ent::RdPtr(pool + 0x28);
  const uint32_t stride = ent::Rd<uint32_t>(pool + 8), count = std::min(ent::Rd<uint32_t>(pool + 0xC), maxSlots);
  const uint32_t mask = ent::Rd<uint32_t>(pool + 0x30);
  if (!items || !flags || stride < 0x80 || stride > 0x10000 || !count || !mask) return out;
  for (uint32_t i = 0; i < count && out.size() < maxN; i++) {
    if ((ent::Rd<uint32_t>(flags + 4ull * i) & mask) != mask) continue;
    const uintptr_t e = items + (uintptr_t)i * stride;
    if (e == skip || ent::Slot(ent::Id(e)) != i) continue;
    Vec3 q;
    if (!PosOf(e, q)) continue;
    const float dx = q.x - p.x, dy = q.y - p.y, dz = q.z - p.z;
    if (dx * dx + dy * dy + dz * dz > radius * radius) continue;
    if (want && !want(e)) continue;
    out.push_back(e);
  }
  return out;
}
Handle HandleOf(uintptr_t e) {
  alignas(16) Handle h;
  if (!g_guid || !ent::Invoke(g_guid, nullptr, e, &h, 2)) return {};
  return h;
}

bool g_reloot = false, g_rich = false;
uint64_t g_tWorld = 0, g_tRelootLog = 0;
int g_relootSum = 0;
std::unordered_set<uint32_t> g_richDone;
uintptr_t g_richPlayer = 0;
// Looted flag: u32 [entity+0xEC] bit 0x10000 (tested before clearing it).
bool Looted(uintptr_t e) { return (ent::Rd<uint32_t>(e + 0xEC) & 0x10000) != 0; }
void WorldTick(uint64_t now) {
  if ((!g_reloot && !g_rich) || now - g_tWorld < 1000) return;
  g_tWorld = now;
  const int st = WorldProven();
  const uintptr_t me = ent::LocalPlayer();
  Vec3 p;
  if (st <= 0 || !me || !PosOf(me, p)) return;
  if (g_reloot && (st & 1)) {
    int n = 0;
    for (uintptr_t e : Near(kObjPool, 0x8000, p, 25.f, me, 40, &Looted))
      if (Handle h = HandleOf(e)) { native::Call(kSetLooted, h, false); n++; }
    for (uintptr_t e : Near(kPedPool, 0x800, p, 25.f, me, 20, &Looted))
      if (Handle h = HandleOf(e)) { native::Call(kSetLooted, h, false); n++; }
    g_relootSum += n;
    if (g_relootSum && now - g_tRelootLog > 10000) {
      Log("money: re-loot - cleared the looted flag %d time(s) in the last 10 s", g_relootSum);
      g_relootSum = 0;
      g_tRelootLog = now;
    }
  }
  if (g_rich && (st & 2)) {
    if (me != g_richPlayer) { g_richDone.clear(); g_richPlayer = me; }
    if (g_richDone.size() > 4096) g_richDone.clear();
    int n = 0;
    auto human = [](uintptr_t e) {
      if (g_richDone.count(ent::Id(e))) return false;
      const uintptr_t arch = ent::RdPtr(e + 0x20);
      const uint32_t kind = arch ? ent::Rd<uint32_t>(arch + 0x264) : 1;
      if (kind && kind != 0xF6A70676) return false;   // non-human test
      return ent::Component(e, 0x20) != 0;
    };
    for (uintptr_t e : Near(kPedPool, 0x800, p, 35.f, me, 24, human)) {
      Handle h = HandleOf(e);
      if (!h) continue;
      native::Call(kSetPedCash, h, 0xFFFF);
      g_richDone.insert(ent::Id(e));
      n++;
    }
    if (n) Log("money: rich NPCs - %d ped(s) now carry $65,535", n);
  }
}
// ---- tick -----------------------------------------------------------------------------------
struct Earn {
  bool base = false;
  int64_t total = 0;
  uintptr_t player = 0;
  uint32_t id = 0;
  uint64_t skipUntil = 0;
} E;
uint64_t g_tBal = 0, g_tPrice = 0;

void EarnStep(const int64_t (&v)[kAccts], uint64_t now) {
  const uintptr_t player = ent::LocalPlayer();
  const uint32_t id = ent::Id(player);
  if (!E.base || player != E.player || id != E.id) {   // first look, load or character switch
    E = Earn{true, v[kTotal], player, id, now + 4000};
    return;
  }
  const int64_t delta = v[kTotal] - E.total;
  E.total = v[kTotal];
  if (!g_earn || delta <= 0 || now < E.skipUntil || now < g_ownUntil) return;
  const int64_t bonus = std::min<int64_t>(delta * (std::clamp(g_earnX, 2, 10) - 1), 5000000);
  if (bonus <= 0) return;
  g_ownUntil = now + 2000;
  if (Give(kCash, bonus)) {
    int64_t t = 0;
    if (Read(kTotal, t)) E.total = t;
    Log("money: earnings +%lld -> bonus %lld", (long long)delta, (long long)bonus);
    ui::NotifyKey("money.msg.earn", Money(bonus).c_str());
  }
}

void Tick() {
  const uint64_t now = NowMs();
  if (now - g_tBal >= 500) {
    g_tBal = now;
    int64_t v[kAccts];
    if (ReadAll(v)) { Publish(v); EarnStep(v, now); }
    else { g_balOk = false; E.base = false; }
  }
  if ((g_free || g_sell || g_noFees || !g_buyP.patches.empty() || !g_sellP.patches.empty() || !g_feeP.patches.empty()) &&
      now - g_tPrice >= 2000) {
    g_tPrice = now;
    CheckReload(g_buyP, false);
    CheckReload(g_sellP, true);
    CheckReload(g_feeP, false);
    if ((g_free && g_buyP.patches.empty()) || (g_sell && g_sellP.patches.empty()) || (g_noFees && g_feeP.patches.empty()))
      SyncPrices(false);
  }
  static uint64_t tStack = 0;
  if (g_stack && now - tStack >= 2000) {
    tStack = now;
    // The registry can be rebuilt (new memory): re-apply when its record array moves.
    const uintptr_t R = ent::RdPtr(game::Rva(kRegistry));
    if (R && ent::RdPtr(R + 0x58) != g_stackRecs) { g_stackP.clear(); ApplyStacks(); }
  }
  WorldTick(now);
}

std::string Bal(int a) { return g_balOk ? "$" + Money(g_bal[a]) : std::string("-"); }

// Item list for the List row.
const std::vector<ui::ListEntry>& Items() {
  static std::vector<ui::ListEntry> v;
  static int lang = -1;
  if (lang != (int)i18n::Current()) {
    lang = (int)i18n::Current();
    v.clear();
    for (size_t i = 0; i < std::size(kItems); i++)
      v.push_back({kItems[i].name, i18n::T(kCatKey[kItems[i].cat]), kItems[i].id, i, ui::ImageKey("items", kItems[i].name)});
  }
  return v;
}
}  // namespace

CPV_GROUP(Money, 15) {
  i18n::Add(kStrings);
  auto ready = [] { return game::Ready(); };
  // Proofs are checked on the script thread; the menu reads the cached result.
  static std::atomic<int> proven{-1};
  static std::atomic<int> payProven{-1};
  auto ok = [ready] { return ready() && proven.load() != 0; };
  auto& m = ui::Tab("money");

  m.Separator("money.sec.bal");
  m.Info("money.cash", [] { return Bal(kPocket); });
  m.Info("money.bank", [] { return Bal(kBank); });
  m.Info("money.stash", [] { return Bal(kStash); });
  m.Info("money.total", [] { return Bal(kTotal); });

  // Amount rows: type the exact value, or Left/Right through common values. Shown with separators.
  auto amountRow = [&m](const char* id, int* v, int min, const std::vector<int>& presets) {
    std::vector<int> p;
    for (int x : presets) if (x >= min) p.push_back(x);
    return &m.Int(id, v, min, kMaxAmount, 1000, "$%d").Presets(p).NoBind().Value([v] { return "$" + Money(*v); });
  };
  std::vector<int> addPresets;
  for (int64_t a : kAmounts) addPresets.push_back((int)a);

  m.Separator("money.sec.cash");
  amountRow("money.addv", &g_addAmt, 1, addPresets);
  m.Action("money.add", [] { script::Run(&AddCash); }).When(ok, "common.unavailable");
  amountRow("money.cashv", &g_cashTo, 0, kSetPresets);
  m.Action("money.set", [] { script::Run(&SetCash); }).Confirm().When(ok, "common.unavailable");
  m.ToggleInt("money.earn", &g_earn, &g_earnX, 2, 10, 1, "x%d").When(ok, "common.unavailable");

  m.Separator("money.sec.bankops");
  auto payOk = [ok] { return ok() && payProven.load() == 1; };
  amountRow("money.bankv", &g_bankTo, 0, kSetPresets);
  m.Action("money.bankset", [] { script::Run([] { SetAccount(kBank); }); }).Confirm().When(payOk, "common.unavailable");
  amountRow("money.stashv", &g_stashTo, 0, kSetPresets);
  m.Action("money.stashset", [] { script::Run([] { SetAccount(kStash); }); }).Confirm().When(payOk, "common.unavailable");

  m.Separator("money.sec.limits");
  m.Toggle("money.bankcap", &g_bankUnlim).NoSave().OnChange([] { script::Run([] { ApplyBankCap(true); }); }).When(ok, "common.unavailable");

  m.Separator("money.sec.more");
  std::vector<std::string> accts = {"money.acct.cash", "money.acct.bank", "money.acct.stash"};
  m.Choice("money.xfrom", &g_xferFrom, accts).NoBind();
  m.Choice("money.xto", &g_xferTo, accts).NoBind();
  amountRow("money.xferv", &g_xferAmt, 1, kSetPresets);
  m.Action("money.xfer", [] { script::Run(&Transfer); }).Confirm().When(payOk, "common.unavailable");
  m.Action("money.mail", [] { script::Run(&SweepMailbox); }).Confirm().When(payOk, "common.unavailable");

  m.Separator("money.sec.shops");
  m.Toggle("money.free", &g_free).OnChange([] { script::Run([] { SyncPrices(true); }); }).When(ready, "ui.notready");
  m.ToggleFloat("money.sell", &g_sell, &g_sellX, 1.5f, 10.f, 0.5f, "%.1fx")
      .OnChange([] { script::Run([] { SyncPrices(true); }); }).When(ready, "ui.notready");

  m.Separator("money.sec.econ");
  m.Toggle("money.nofees", &g_noFees).NoSave().OnChange([] { script::Run([] { SyncPrices(true); }); }).When(ready, "ui.notready");
  m.ToggleFloat("money.stack", &g_stack, &g_stackX, 1.5f, 50.f, 0.5f, "%.1fx").NoSave()
      .OnChange([] { script::Run([] { SyncStacks(true); }); }).When(ready, "ui.notready");
  m.Action("money.sellall", [] { script::Run(&SellAll); }).Confirm().When(ok, "common.unavailable");
  m.Toggle("money.reloot", &g_reloot).NoSave().When(ready, "ui.notready");
  m.Toggle("money.rich", &g_rich).NoSave().When(ready, "ui.notready");
  auto& en = m.Sub("money.ent");
  en.Action("money.ent.refresh", [] { script::Run(&RefreshEnterprises); }).When(ready, "ui.notready");
  en.Info("money.ent.sel", [] {
    std::lock_guard<std::mutex> l(g_entMx);
    for (auto& e : g_ents) if (e.id == g_entSel) return e.name;
    return std::string("-");
  });
  en.List("money.ent.list", &EntList, [](const ui::ListEntry& e) { g_entSel = (uint32_t)e.data; });
  en.Action("money.ent.max", [] { script::Run([] { EntAction(0); }); }).Confirm().When(ready, "ui.notready");
  en.Action("money.ent.claim", [] { script::Run([] { EntAction(1); }); }).When(ready, "ui.notready");
  en.Action("money.ent.tier", [] { script::Run([] { EntAction(2); }); }).Confirm().When(ready, "ui.notready");

  // Player tab: infinite items (uses the item give and count above).
  auto& pl = ui::Tab("player");
  pl.Separator("pl.sec.items");
  pl.Toggle("pl.infitems", &g_infItems).When(ok, "common.unavailable");

  m.Separator("money.sec.items");
  auto& it = m.Sub("money.items");
  it.Int("money.item.count", &g_itemCount, 1, 99).NoBind();
  it.List("money.item.list", &Items, [](const ui::ListEntry& e) {
    const size_t i = (size_t)e.data;
    const int count = std::clamp(g_itemCount, 1, 99);
    script::Run([i, count] {
      if (!ItemStore()) { ui::NotifyKey("money.msg.nostore"); return; }
      const ItemDef& d = kItems[i];
      if (Give(world::Joaat(d.id), count)) ui::NotifyKey("money.msg.gave", count, d.name);
      else ui::NotifyKey("money.msg.nogive", d.name);
    });
  }).When(ok, "common.unavailable");

  script::Every("money", [] {
    if (proven.load() < 0 && game::Base()) {
      bool p = Proven();
      proven = p ? 1 : 0;
      Log("money: game functions %s", p ? "proven" : "did not match - money tools stay off");
      if (p) {
        payProven = PayProven() ? 1 : 0;
        TakeRouteProven();   // logs its own result; lowering bank/stash reports a refusal if it failed
        DirectProven();
      }
    }
    if (proven.load() == 1) { Tick(); ItemsTick(); }
  });
  features::OnShutdown([] {
    script::RunSync([] { Restore(g_feeP); Restore(g_buyP); Restore(g_sellP); RestoreLimits(); RestoreStacks(); }, 800);
  });
}
