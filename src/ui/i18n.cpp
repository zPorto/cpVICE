#include "i18n.hpp"
#include <unordered_map>
#include <cstdarg>
#include <cstdio>

namespace cpv::i18n {
namespace {
std::mutex g_mx;
std::unordered_map<std::string, const Entry*>& Table() {
  static std::unordered_map<std::string, const Entry*> t;
  return t;
}
std::atomic<int> g_lang{0};

// Strings owned by the core: tabs, menu chrome, settings, shared notes.
CPV_STRINGS(kCore) = {
    // Tabs
    {"player", "Player", "Jogador", "Jugador"},
    {"player.d", "Survival, protection, police and your character.", "Sobrevivência, proteção, polícia e seu personagem.", "Supervivencia, protección, policía y tu personaje."},
    {"money", "Money & items", "Dinheiro e itens", "Dinero y objetos"},
    {"money.d", "Cash, bank and stash, shop prices and your inventory.", "Dinheiro, banco e esconderijo, preços das lojas e seu inventário.", "Efectivo, banco y alijo, precios de tiendas y tu inventario."},
    {"weapon", "Weapons", "Armas", "Armas"},
    {"weapon.d", "Give weapons, ammo and how your guns handle.", "Dar armas, munição e o comportamento das suas armas.", "Dar armas, munición y cómo se comportan tus armas."},
    {"move", "Movement", "Movimento", "Movimiento"},
    {"move.d", "Noclip, jumping, running, swimming and parachuting.", "Noclip, pulo, corrida, natação e paraquedas.", "Noclip, salto, carrera, natación y paracaídas."},
    {"teleport", "Teleport", "Teleporte", "Teletransporte"},
    {"teleport.d", "Waypoint, saved spots and every named place on the map.", "Marcador, locais salvos e todos os lugares do mapa.", "Marcador, sitios guardados y todos los lugares del mapa."},
    {"vehicle", "Vehicle", "Veículo", "Vehículo"},
    {"vehicle.d", "Protection, seatbelt and driving helpers for your ride.", "Proteção, cinto e ajudas de direção para o seu carro.", "Protección, cinturón y ayudas de conducción."},
    {"world", "World", "Mundo", "Mundo"},
    {"world.d", "Time, weather, slow motion and traffic.", "Hora, clima, câmera lenta e trânsito.", "Hora, clima, cámara lenta y tráfico."},
    {"progress", "Progress", "Progresso", "Progreso"},
    {"progress.d", "Finder for banks, safes, contracts, clues and activities.", "Localizador de bancos, cofres, contratos, pistas e atividades.", "Buscador de bancos, cajas fuertes, contratos, pistas y actividades."},
    {"hud", "HUD", "HUD", "HUD"},
    {"hud.d", "On-screen readouts: speed, position and clock.", "Informações na tela: velocidade, posição e relógio.", "Datos en pantalla: velocidad, posición y reloj."},
    {"debug", "Debug lab", "Laboratório de depuração", "Laboratorio de depuración"},
    {"debug.d", "Developer tools: record what changes in the game while you play, scan memory for values and find stable pointers. Debug mode only.",
     "Ferramentas de desenvolvimento: grava o que muda no jogo enquanto você joga, procura valores na memória e acha ponteiros estáveis. Só no modo de depuração.",
     "Herramientas de desarrollo: graba lo que cambia en el juego mientras juegas, busca valores en la memoria y encuentra punteros estables. Solo en modo de depuración."},
    {"settings", "Settings", "Configurações", "Ajustes"},
    {"settings.d", "Language, menu key, hotkeys, layout and the trainer itself.", "Idioma, tecla do menu, atalhos, layout e o próprio trainer.", "Idioma, tecla del menú, atajos, diseño y el propio trainer."},

    // Root page
    {"ui.sep.play", "Gameplay", "Jogabilidade", "Jugabilidad"},
    {"ui.sep.world", "World & story", "Mundo e história", "Mundo e historia"},
    {"ui.sep.app", "Interface", "Interface", "Interfaz"},
    {"ui.active", "Active now", "Ativos agora", "Activos ahora"},
    {"ui.active.d", "Everything you have switched on, in one place. Press Enter on a row to turn it off.", "Tudo o que você ligou, em um só lugar. Pressione Enter em uma linha para desligar.", "Todo lo que has activado, en un solo lugar. Pulsa Enter en una fila para apagarlo."},
    {"ui.active.none", "Nothing is switched on", "Nada está ligado", "No hay nada activado"},
    {"ui.pause", "Pause all features", "Pausar todas as funções", "Pausar todas las funciones"},
    {"ui.pause.d", "Turns off everything that is on and remembers it; press again to turn the same features back on. Use it to save the game, or to find which feature the game reacts to.",
     "Desliga tudo o que está ligado e lembra; aperte de novo para religar as mesmas funções. Use para salvar o jogo ou descobrir a qual função o jogo reage.",
     "Apaga todo lo que está activado y lo recuerda; pulsa de nuevo para volver a activar las mismas funciones. Úsalo para guardar la partida o para saber a qué función reacciona el juego."},
    {"ui.pause.chip", "%d paused", "%d pausadas", "%d en pausa"},
    {"ui.pause.msg.off", "Paused %d features", "%d funções pausadas", "%d funciones en pausa"},
    {"ui.pause.msg.on", "Resumed %d features", "%d funções religadas", "%d funciones reactivadas"},
    {"ui.hotkeys", "Hotkeys", "Atalhos", "Atajos"},
    {"ui.hotkeys.d", "See, add, change and remove the keys bound to features.", "Veja, adicione, altere e remova as teclas dos recursos.", "Ve, añade, cambia y quita las teclas de las funciones."},
    {"ui.chip.on", "%d on", "%d lig.", "%d act."},

    // Common
    {"common.on", "On", "Ligado", "Activado"},
    {"common.off", "Off", "Desligado", "Desactivado"},
    {"common.unavailable", "Not available in this game build.", "Indisponível nesta versão do jogo.", "No disponible en esta versión del juego."},
    {"common.done", "Done.", "Feito.", "Hecho."},
    {"common.failed", "That did not work right now.", "Isso não funcionou agora.", "Eso no funcionó ahora."},
    {"common.needvehicle", "Get in a vehicle first.", "Entre em um veículo primeiro.", "Súbete a un vehículo primero."},
    {"common.onfoot", "Only works on foot.", "Só funciona a pé.", "Solo funciona a pie."},
    {"common.loading", "Waiting for the game...", "Aguardando o jogo...", "Esperando al juego..."},
    {"common.confirm", "Press again to confirm", "Pressione de novo para confirmar", "Pulsa otra vez para confirmar"},

    // Menu chrome
    {"ui.search", "Search", "Buscar", "Buscar"},
    {"ui.search.d", "Find any feature by typing part of its name.", "Encontre qualquer recurso digitando parte do nome.", "Encuentra cualquier función escribiendo parte del nombre."},
    {"ui.search.hint", "Type to filter", "Digite para filtrar", "Escribe para filtrar"},
    {"ui.noresults", "No matches", "Nenhum resultado", "Sin resultados"},
    {"ui.h.move", "move", "mover", "mover"},
    {"ui.h.change", "change", "alterar", "cambiar"},
    {"ui.h.select", "select", "escolher", "elegir"},
    {"ui.h.back", "back", "voltar", "volver"},
    {"ui.h.bind", "hotkey", "atalho", "atajo"},
    {"ui.h.search", "search", "buscar", "buscar"},
    {"ui.key.bound", "Hotkey", "Atalho", "Atajo"},
    {"ui.key.edit", "F11 change  \xC2\xB7  Del remove", "F11 altera  \xC2\xB7  Del remove", "F11 cambia  \xC2\xB7  Supr quita"},
    {"ui.key.add", "Press F11 to give this a hotkey", "Pressione F11 para criar um atalho", "Pulsa F11 para darle un atajo"},
    {"ui.bind.title", "Set a hotkey for", "Definir atalho para", "Asignar atajo a"},
    {"ui.bind.press", "Press the key now. Hold Ctrl, Shift or Alt for a combination.\nEsc cancels  \xC2\xB7  Delete removes the hotkey", "Pressione a tecla agora. Segure Ctrl, Shift ou Alt para combinar.\nEsc cancela  \xC2\xB7  Delete remove o atalho", "Pulsa la tecla ahora. Mantén Ctrl, Mayús o Alt para combinar.\nEsc cancela  \xC2\xB7  Supr quita el atajo"},
    {"ui.bind.menu", "Press the new key that opens and closes cpVICE.\nEsc cancels", "Pressione a nova tecla que abre e fecha o cpVICE.\nEsc cancela", "Pulsa la nueva tecla que abre y cierra cpVICE.\nEsc cancela"},
    {"ui.bind.set", "%s  \xC2\xB7  %s", "%s  \xC2\xB7  %s", "%s  \xC2\xB7  %s"},
    {"ui.bind.cleared", "Hotkey removed from %s", "Atalho removido de %s", "Atajo quitado de %s"},
    {"ui.bind.moved", "%s was taken from %s", "%s foi retirado de %s", "%s se quitó de %s"},
    {"ui.bind.menukey", "That key opens the menu - pick another", "Essa tecla abre o menu - escolha outra", "Esa tecla abre el menú - elige otra"},
    {"ui.welcome", "cpVICE loaded - press %s to open", "cpVICE carregado - pressione %s para abrir", "cpVICE cargado - pulsa %s para abrir"},
    {"ui.ready", "Connected to the game", "Conectado ao jogo", "Conectado al juego"},
    {"ui.notready", "Game not hooked yet: features are waiting", "Jogo ainda não conectado: recursos aguardando", "Juego aún no conectado: funciones en espera"},

    // Hotkey manager
    {"set.binds", "Hotkeys", "Atalhos", "Atajos"},
    {"set.binds.d", "Every feature with a key. Enter changes it, Delete removes it.", "Todos os recursos com tecla. Enter altera, Delete remove.", "Todas las funciones con tecla. Enter cambia, Supr quita."},
    {"set.binds.none", "No hotkeys yet - add one above", "Nenhum atalho ainda - adicione acima", "Aún no hay atajos - añade uno arriba"},
    {"hk.sep.general", "Behaviour", "Comportamento", "Comportamiento"},
    {"hk.sep.add", "New hotkey", "Novo atalho", "Nuevo atajo"},
    {"hk.sep.list", "Your hotkeys", "Seus atalhos", "Tus atajos"},
    {"hk.sep.manage", "Manage", "Gerenciar", "Gestionar"},
    {"set.hk.on", "Hotkeys enabled", "Atalhos ativados", "Atajos activados"},
    {"set.hk.on.d", "Turn every hotkey off at once without losing them.", "Desliga todos os atalhos de uma vez sem perdê-los.", "Apaga todos los atajos a la vez sin perderlos."},
    {"set.hk.toasts", "Show hotkey messages", "Mostrar mensagens dos atalhos", "Mostrar mensajes de atajos"},
    {"set.hk.toasts.d", "A short message tells you what a hotkey just did.", "Uma mensagem curta diz o que o atalho fez.", "Un mensaje corto te dice lo que hizo el atajo."},
    {"hk.add", "Add a hotkey", "Adicionar atalho", "Añadir atajo"},
    {"hk.add.d", "Pick any feature from the list, then press the key you want for it.", "Escolha um recurso na lista e pressione a tecla desejada.", "Elige una función de la lista y pulsa la tecla que quieras."},
    {"hk.reset", "Restore default hotkeys", "Restaurar atalhos padrão", "Restaurar atajos por defecto"},
    {"hk.reset.d", "Removes your changes and puts the built-in hotkeys back.", "Remove suas alterações e volta os atalhos padrão.", "Quita tus cambios y vuelve a los atajos de fábrica."},
    {"hk.reset.done", "Default hotkeys restored", "Atalhos padrão restaurados", "Atajos por defecto restaurados"},
    {"hk.clear", "Remove all hotkeys", "Remover todos os atalhos", "Quitar todos los atajos"},
    {"hk.clear.d", "Unbinds every feature. Restore the defaults any time.", "Desvincula todos os recursos. Restaure o padrão quando quiser.", "Desvincula todas las funciones. Restaura los de fábrica cuando quieras."},
    {"hk.clear.done", "All hotkeys removed", "Todos os atalhos removidos", "Todos los atajos quitados"},

    // Settings
    {"set.sep.general", "General", "Geral", "General"},
    {"set.sep.look", "Look", "Aparência", "Aspecto"},
    {"set.sep.trainer", "Trainer", "Trainer", "Trainer"},
    {"set.sep.place", "Position & size", "Posição e tamanho", "Posición y tamaño"},
    {"set.sep.style", "Style", "Estilo", "Estilo"},
    {"set.sep.reset", "Reset", "Redefinir", "Restablecer"},
    {"set.lang", "Language", "Idioma", "Idioma"},
    {"set.lang.d", "Interface language.", "Idioma da interface.", "Idioma de la interfaz."},
    {"set.key", "Open menu key", "Tecla do menu", "Tecla del menú"},
    {"set.key.d", "Key that opens and closes cpVICE. Press Enter, then the new key.", "Tecla que abre e fecha o cpVICE. Pressione Enter e depois a nova tecla.", "Tecla que abre y cierra cpVICE. Pulsa Enter y luego la nueva tecla."},
    {"set.pad", "Controller shortcut", "Atalho no controle", "Atajo en el mando"},
    {"set.pad.d", "Open with RB/R1 + D-pad Right. A/Cross selects, B/Circle goes back, X/Square sets a hotkey. Works with Xbox and PlayStation controllers.", "Abra com RB/R1 + Direcional direito. A/X seleciona, B/Círculo volta, X/Quadrado define atalho. Funciona com controles Xbox e PlayStation.", "Abre con RB/R1 + Cruceta derecha. A/Equis elige, B/Círculo vuelve, X/Cuadrado asigna atajo. Funciona con mandos Xbox y PlayStation."},
    {"set.layout", "Layout", "Layout", "Diseño"},
    {"set.layout.d", "Menu position, size and look.", "Posição, tamanho e aparência do menu.", "Posición, tamaño y aspecto del menú."},
    {"set.side", "Menu side", "Lado do menu", "Lado del menú"},
    {"set.side.d", "Which side of the screen the menu sits on.", "Em que lado da tela o menu fica.", "En qué lado de la pantalla va el menú."},
    {"set.side.o.right", "Right", "Direita", "Derecha"},
    {"set.side.o.left", "Left", "Esquerda", "Izquierda"},
    {"set.scale", "Menu scale", "Escala do menu", "Escala del menú"},
    {"set.scale.d", "Overall size of the menu.", "Tamanho geral do menu.", "Tamaño general del menú."},
    {"set.rows", "Visible rows", "Linhas visíveis", "Filas visibles"},
    {"set.rows.d", "How many rows show before the list scrolls.", "Quantas linhas aparecem antes de rolar.", "Cuántas filas se ven antes de desplazar."},
    {"set.opacity", "Background opacity", "Opacidade do fundo", "Opacidad del fondo"},
    {"set.opacity.d", "How see-through the menu panels are.", "Transparência dos painéis do menu.", "Transparencia de los paneles del menú."},
    {"set.accent", "Accent colour", "Cor de destaque", "Color de acento"},
    {"set.accent.d", "Colour of the bars and highlights.", "Cor das barras e destaques.", "Color de las barras y resaltes."},
    {"set.accent.o.dusk", "Vice Dusk", "Crepúsculo Vice", "Atardecer Vice"},
    {"set.accent.o.ocean", "Ocean", "Oceano", "Océano"},
    {"set.accent.o.lime", "Lime", "Lima", "Lima"},
    {"set.accent.o.ember", "Ember", "Brasa", "Brasa"},
    {"set.accent.o.mono", "Mono", "Mono", "Mono"},
    {"set.preview", "Info panel", "Painel de informações", "Panel de información"},
    {"set.preview.d", "Show the description panel under the menu.", "Mostra o painel de descrição abaixo do menu.", "Muestra el panel de descripción bajo el menú."},
    {"set.block", "Block game input", "Bloquear controles do jogo", "Bloquear controles del juego"},
    {"set.block.d", "While the menu is open, menu keys do not reach the game.", "Com o menu aberto, as teclas do menu não chegam ao jogo.", "Con el menú abierto, las teclas del menú no llegan al juego."},
    {"set.toasts", "Notifications", "Notificações", "Notificaciones"},
    {"set.toasts.d", "Show short messages when something happens.", "Mostra mensagens curtas quando algo acontece.", "Muestra mensajes cortos cuando pasa algo."},
    {"set.save", "Save settings now", "Salvar configurações agora", "Guardar ajustes ahora"},
    {"set.save.d", "Settings also save automatically.", "As configurações também são salvas automaticamente.", "Los ajustes también se guardan solos."},
    {"set.saved", "Settings saved", "Configurações salvas", "Ajustes guardados"},
    {"set.reset", "Reset layout", "Redefinir layout", "Restablecer diseño"},
    {"set.reset.d", "Puts position, size and colours back to default.", "Volta posição, tamanho e cores ao padrão.", "Devuelve posición, tamaño y colores a los de fábrica."},
    {"set.status", "Status", "Status", "Estado"},
    {"set.status.d", "Game image, natives and the script hook.", "Imagem do jogo, natives e o hook de script.", "Imagen del juego, natives y el hook de script."},
    {"set.debug", "Debug mode", "Modo de depuração", "Modo de depuración"},
    {"set.debug.d", "Shows troubleshooting tools on the main page (Pause all features, Debug lab). Leave it off for normal play.", "Mostra ferramentas de diagnóstico na página principal (Pausar todas as funções, Laboratório de depuração). Deixe desligado no uso normal.", "Muestra herramientas de diagnóstico en la página principal (Pausar todas las funciones, Laboratorio de depuración). Déjalo apagado para jugar normalmente."},
    {"set.unload", "Unload cpVICE", "Descarregar cpVICE", "Descargar cpVICE"},
    {"set.unload.d", "Turns every feature off and removes the trainer from the game.", "Desliga todos os recursos e remove o trainer do jogo.", "Apaga todas las funciones y quita el trainer del juego."},
    {"set.about", "About", "Sobre", "Acerca de"},
    {"set.about.d", "cpVICE - a singleplayer trainer for GTA VI. Practical, fast, yours.", "cpVICE - um trainer singleplayer para GTA VI. Prático, rápido, seu.", "cpVICE - un trainer para un jugador de GTA VI. Práctico, rápido, tuyo."},
};
}  // namespace

void Add(const Entry* e, size_t n) {
  std::lock_guard lk(g_mx);
  auto& t = Table();
  for (size_t i = 0; i < n; i++)
    if (e[i].key) t[e[i].key] = &e[i];
}

Lang Current() { return (Lang)g_lang.load(); }
void Set(Lang l) { if ((int)l >= 0 && l < Lang::Count) g_lang = (int)l; }
const char* LangName(Lang l) {
  switch (l) {
    case Lang::PT_BR: return "Português (Brasil)";
    case Lang::ES: return "Español";
    default: return "English";
  }
}

const char* Find(const char* key) {
  if (!key) return nullptr;
  static bool once = (Add(kCore, sizeof kCore / sizeof kCore[0]), true);
  (void)once;
  std::lock_guard lk(g_mx);
  auto& t = Table();
  auto it = t.find(key);
  if (it == t.end()) return nullptr;
  const Entry* e = it->second;
  const char* s = nullptr;
  switch (Current()) {
    case Lang::PT_BR: s = e->pt; break;
    case Lang::ES: s = e->es; break;
    default: s = e->en; break;
  }
  return (s && *s) ? s : e->en;
}

const char* T(const char* key) {
  const char* s = Find(key);
  return s ? s : (key ? key : "");
}

std::string F(const char* key, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, key);
  vsnprintf(buf, sizeof buf, T(key), ap);
  va_end(ap);
  return buf;
}
}  // namespace cpv::i18n
