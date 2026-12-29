==============================================================================
  cpVICE - singleplayer trainer for GTA VI 1.0.2.1 (PC recomp hosts)
==============================================================================

  English ............ section 1
  Português (BR) ..... seção 2
  Español ............ sección 3

  Project page and newest version: https://github.com/zPorto/cpVICE


==============================================================================
  1. ENGLISH
==============================================================================

WHAT YOU NEED
  - Windows 10 or 11, 64-bit.
  - GTA VI 1.0.2.1 running under a PC recomp host (LarpCity, VODKA, Victory,
    Leonida, Vesper, ...).

INSTALL
  1. Extract the whole zip into a folder of your choice (for example
     Documents\cpVICE). Do not run it from inside the zip.
  2. Keep cpVICE.exe and cpVICE.dll in the same folder. Nothing else is needed.

HOW TO USE
  1. Start the game.
  2. Run cpVICE.exe. The window shows whether the game is running.
  3. Click "Load". When it says "Ready: press Insert", go back to the game.
  4. Press Insert to open or close the menu.
     Controller: hold RB / R1 and press D-pad right.

  Useful options in the launcher window:
  - "Load automatically when the game starts": you only need to open
    cpVICE.exe, it loads the trainer by itself.
  - "Close this window after loading".
  - "Unload" takes the trainer out of the game again.
  - EN / PT / ES at the top right changes the language.

MENU CONTROLS
  Action               Keyboard                    Controller
  Open / close         Insert (you can change it)  RB/R1 + D-pad right
  Move                 Up / Down arrows            D-pad
  Change a value       Left / Right arrows         D-pad left / right
  Select / switch      Enter                       A / Cross
  Back                 Backspace                   B / Circle
  Search everything    Ctrl+F or F3                -
  Hotkey for a row     F11                         X / Square
  Type an exact value  digits, Enter applies, Esc cancels

IMPORTANT NOTES
  - Singleplayer only.
  - Make a manual save before trying options that change money, items or
    your personal vehicle.
  - Options marked "experimental" have not been confirmed in game yet. If one
    misbehaves, switch it off and tell us (see "Problems" below).
  - If a row is greyed out, that option could not be verified on your game
    version and was disabled for safety.
  - Updates: when a new version is out, the launcher shows what is new.
    "Update now and restart" downloads it from GitHub, checks it and replaces
    the files for you.

ANTIVIRUS WARNING (Windows Defender "Trojan")
  Windows Defender or another antivirus may flag cpVICE.exe or cpVICE.dll.
  This is a false alarm. A trainer has to load its menu into the game's
  process, and some malware uses the same technique, so antivirus programs
  that judge by behaviour sometimes block it. cpVICE is open source: all of
  its code is public on the project page.
  To be safe:
  1. Only download cpVICE from https://github.com/zPorto/cpVICE/releases
  2. Check the zip: the release page shows a "sha256" next to the file.
     In PowerShell run:  Get-FileHash .\cpVICE-vX.Y.Z-win64.zip
     The two values must match.
  3. If it matches and Defender blocked it: Windows Security > Virus & threat
     protection > Protection history > open the cpVICE entry > Actions >
     Allow on device. Then extract the zip again.
  Do not turn your antivirus off.

PROBLEMS
  - Log, settings and crash notes are in %LOCALAPPDATA%\cpVICE
    (the launcher's "Open log" and "Settings folder" buttons open it).
  - "cpVICE.dll was not found": put both files in the same folder.
  - "Could not open the game process": run cpVICE.exe as administrator.
  - Menu does not appear: click Unload, then Load again.
  - To report a problem, open an issue on the project page and attach log.txt.

UNINSTALL
  Delete the cpVICE folder and %LOCALAPPDATA%\cpVICE. Nothing else is
  installed.


==============================================================================
  2. PORTUGUÊS (BRASIL)
==============================================================================

O QUE VOCÊ PRECISA
  - Windows 10 ou 11, 64 bits.
  - GTA VI 1.0.2.1 rodando em um host de recomp para PC (LarpCity, VODKA,
    Victory, Leonida, Vesper, ...).

INSTALAÇÃO
  1. Extraia o zip inteiro para uma pasta de sua escolha (por exemplo
     Documentos\cpVICE). Não execute de dentro do zip.
  2. Mantenha cpVICE.exe e cpVICE.dll na mesma pasta. Não precisa de mais nada.

COMO USAR
  1. Abra o jogo.
  2. Execute o cpVICE.exe. A janela mostra se o jogo está aberto.
  3. Clique em "Carregar". Quando aparecer "Pronto: aperte Insert", volte
     para o jogo.
  4. Aperte Insert para abrir ou fechar o menu.
     Controle: segure RB / R1 e aperte o direcional para a direita.

  Opções úteis na janela do inicializador:
  - "Carregar automaticamente quando o jogo abrir": basta abrir o cpVICE.exe,
    ele carrega o trainer sozinho.
  - "Fechar esta janela depois de carregar".
  - "Descarregar" tira o trainer do jogo.
  - EN / PT / ES no canto superior direito muda o idioma.

CONTROLES DO MENU
  Ação                    Teclado                    Controle
  Abrir / fechar          Insert (dá para trocar)    RB/R1 + direcional dir.
  Mover                   Setas cima / baixo         Direcional
  Mudar um valor          Setas esquerda / direita   Direcional esq. / dir.
  Selecionar / ligar      Enter                      A / X (Cross)
  Voltar                  Backspace                  B / Círculo
  Buscar em tudo          Ctrl+F ou F3               -
  Atalho para uma linha   F11                        X / Quadrado
  Digitar um valor exato  números, Enter aplica, Esc cancela

AVISOS IMPORTANTES
  - Apenas para o modo singleplayer.
  - Faça um save manual antes de testar opções que mudam dinheiro, itens ou
    o seu veículo pessoal.
  - Opções marcadas como "experimental" ainda não foram confirmadas no jogo.
    Se alguma se comportar mal, desligue e nos avise (veja "Problemas").
  - Se uma linha aparece em cinza, aquela opção não pôde ser verificada na
    sua versão do jogo e foi desativada por segurança.
  - Atualizações: quando sai uma versão nova, o inicializador mostra as
    novidades. "Atualizar agora e reiniciar" baixa do GitHub, confere o
    arquivo e troca os arquivos para você.

AVISO DE ANTIVÍRUS (Windows Defender "Trojan")
  O Windows Defender ou outro antivírus pode acusar o cpVICE.exe ou o
  cpVICE.dll. É um alarme falso. Um trainer precisa carregar o seu menu
  dentro do processo do jogo, e alguns vírus usam a mesma técnica, por isso
  antivírus que julgam pelo comportamento às vezes bloqueiam. O cpVICE é de
  código aberto: todo o código é público na página do projeto.
  Para ter segurança:
  1. Baixe o cpVICE somente em https://github.com/zPorto/cpVICE/releases
  2. Confira o zip: a página da versão mostra um "sha256" ao lado do arquivo.
     No PowerShell execute:  Get-FileHash .\cpVICE-vX.Y.Z-win64.zip
     Os dois valores precisam ser iguais.
  3. Se forem iguais e o Defender bloqueou: Segurança do Windows > Proteção
     contra vírus e ameaças > Histórico de proteção > abra o item do cpVICE >
     Ações > Permitir no dispositivo. Depois extraia o zip de novo.
  Não desligue o seu antivírus.

PROBLEMAS
  - Log, configurações e registros de falha ficam em %LOCALAPPDATA%\cpVICE
    (os botões "Abrir log" e "Pasta de configurações" abrem essa pasta).
  - "cpVICE.dll não foi encontrado": coloque os dois arquivos na mesma pasta.
  - "Não foi possível abrir o processo do jogo": execute o cpVICE.exe como
    administrador.
  - O menu não aparece: clique em Descarregar e depois em Carregar de novo.
  - Para relatar um problema, abra uma issue na página do projeto e anexe o
    log.txt.

DESINSTALAR
  Apague a pasta do cpVICE e a pasta %LOCALAPPDATA%\cpVICE. Nada mais é
  instalado.


==============================================================================
  3. ESPAÑOL
==============================================================================

QUÉ NECESITAS
  - Windows 10 u 11, 64 bits.
  - GTA VI 1.0.2.1 ejecutándose en un host de recomp para PC (LarpCity,
    VODKA, Victory, Leonida, Vesper, ...).

INSTALACIÓN
  1. Extrae el zip completo en una carpeta que elijas (por ejemplo
     Documentos\cpVICE). No lo ejecutes desde dentro del zip.
  2. Mantén cpVICE.exe y cpVICE.dll en la misma carpeta. No hace falta nada
     más.

CÓMO USARLO
  1. Abre el juego.
  2. Ejecuta cpVICE.exe. La ventana muestra si el juego está abierto.
  3. Haz clic en "Cargar". Cuando diga "Listo: pulsa Insert", vuelve al juego.
  4. Pulsa Insert para abrir o cerrar el menú.
     Mando: mantén RB / R1 y pulsa la cruceta a la derecha.

  Opciones útiles en la ventana del lanzador:
  - "Cargar automáticamente al abrir el juego": solo tienes que abrir
    cpVICE.exe, carga el trainer por sí solo.
  - "Cerrar esta ventana después de cargar".
  - "Descargar" saca el trainer del juego.
  - EN / PT / ES arriba a la derecha cambia el idioma.

CONTROLES DEL MENÚ
  Acción                   Teclado                     Mando
  Abrir / cerrar           Insert (se puede cambiar)   RB/R1 + cruceta der.
  Moverse                  Flechas arriba / abajo      Cruceta
  Cambiar un valor         Flechas izquierda / derecha Cruceta izq. / der.
  Seleccionar / activar    Enter                       A / Cruz
  Volver                   Retroceso (Backspace)       B / Círculo
  Buscar en todo           Ctrl+F o F3                 -
  Atajo para una fila      F11                         X / Cuadrado
  Escribir un valor exacto números, Enter aplica, Esc cancela

NOTAS IMPORTANTES
  - Solo para el modo un jugador.
  - Haz un guardado manual antes de probar opciones que cambian dinero,
    objetos o tu vehículo personal.
  - Las opciones marcadas como "experimental" aún no se han confirmado en el
    juego. Si alguna falla, desactívala y avísanos (mira "Problemas").
  - Si una fila aparece en gris, esa opción no se pudo verificar en tu
    versión del juego y se desactivó por seguridad.
  - Actualizaciones: cuando sale una versión nueva, el lanzador muestra las
    novedades. "Actualizar ahora y reiniciar" la descarga de GitHub, la
    comprueba y cambia los archivos por ti.

AVISO DEL ANTIVIRUS (Windows Defender "Trojan")
  Windows Defender u otro antivirus puede marcar cpVICE.exe o cpVICE.dll.
  Es una falsa alarma. Un trainer tiene que cargar su menú dentro del
  proceso del juego, y algunos programas maliciosos usan la misma técnica,
  por eso los antivirus que juzgan por comportamiento a veces lo bloquean.
  cpVICE es de código abierto: todo su código es público en la página del
  proyecto.
  Para estar seguro:
  1. Descarga cpVICE solo desde https://github.com/zPorto/cpVICE/releases
  2. Comprueba el zip: la página de la versión muestra un "sha256" junto al
     archivo. En PowerShell ejecuta:  Get-FileHash .\cpVICE-vX.Y.Z-win64.zip
     Los dos valores deben coincidir.
  3. Si coinciden y Defender lo bloqueó: Seguridad de Windows > Protección
     antivirus y contra amenazas > Historial de protección > abre la entrada
     de cpVICE > Acciones > Permitir en el dispositivo. Luego extrae el zip
     de nuevo.
  No desactives tu antivirus.

PROBLEMAS
  - El registro, los ajustes y las notas de fallos están en
    %LOCALAPPDATA%\cpVICE (los botones "Abrir registro" y "Carpeta de
    ajustes" abren esa carpeta).
  - "No se encontró cpVICE.dll": pon los dos archivos en la misma carpeta.
  - "No se pudo abrir el proceso del juego": ejecuta cpVICE.exe como
    administrador.
  - El menú no aparece: haz clic en Descargar y luego en Cargar otra vez.
  - Para informar de un problema, abre un issue en la página del proyecto y
    adjunta log.txt.

DESINSTALAR
  Borra la carpeta de cpVICE y la carpeta %LOCALAPPDATA%\cpVICE. No se
  instala nada más.
