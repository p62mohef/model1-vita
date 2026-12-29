# Model 1 en PS Vita

Basado en [model1-recomps](https://github.com/svera/model1-recomps), que a su vez parte de [vf1-recomp](https://github.com/mr-finster/vf1-recomp). Una sola app para todos los juegos.

## Instalar
1. Copia a `ux0:data/model1/` los zips de los juegos que quieras y, donde lo pone, el de la placa de entrada/salida:

| Juego | Zips |
| --- | --- |
| Star Wars Arcade | `swa.zip`, `model1io.zip` |
| Virtua Racing | `vr.zip`, `model1io.zip` |
| Virtua Fighter | `vf.zip`, `model1io.zip` |
| Wing War | `wingwar.zip` (y `model1io2.zip`, opcional: sin él se imita su placa, se ve igual y va más rápido) |
| NetMerc | `netmerc.zip` (su placa se imita siempre; probada la real, es la misma partida) |

2. Instala `model1-vita.vpk` con VitaShell y ábrelo.
3. Elige el juego con la cruceta. **X** juega y **cuadrado** abre sus ajustes. Si algo falla, mira `log.txt`.

`ux0:data/model1/demo.txt` hace que un juego se juegue solo y apunte la velocidad y el sonido cada 500 fotogramas. Dentro: el juego (`swa`, `vr`, `vf`, `wingwar`, `netmerc`) y el modo (`native`, `wide`, `4:3`, o `bench` para medir, en `bench.txt`), por ejemplo `vr native`. Bórralo para volver a lo normal.

Mientras juegas, `ux0:data/model1/perf.txt` recibe cada diez segundos lo que tarda cada parte: placa, `noting` (2D y copia de la lista 3D), sonido, dibujo y esperas; debajo, en qué se va cada imagen (ordenar, capas, polígonos, pantalla) y el núcleo del juego. Es lo que hace falta para saber qué optimizar.

La placa de entrada/salida se imita en todos los juegos: es el mismo juego y ahorra emular su procesador.

Sin ROMs hace la prueba de núcleos y una autocomprobación.

Si un juego se cierra: `log.txt` dice hasta dónde llegó. Para acotar el fallo, en el menú mantén **L** al pulsar X (sin código recompilado) o **R** (un solo núcleo y 4:3); las dos van lentas.

## Imagen
Jugando, Select+cuadrado cambia entre tres modos (un aviso abajo dice cuál, un par de segundos):
- **Nativo**: el 3D se dibuja a 960x544, los píxeles de la pantalla. El 2D se amplía suavizado.
- **720x384**: la misma vista ancha con menos píxeles; la pantalla la amplía.
- **4:3 original**: 496x384.

Virtua Racing y Wing War se ven con el detalle de la recreativa. Select+triángulo activa los extras del repo (se ve más lejos y siempre con los modelos más detallados), que dibujan muchos más polígonos y van bastante más lentos.

## Compilar
Pon los zips en `roms/` y, en WSL, desde esta carpeta (`rec`, solo la primera vez o si cambia el generador):

    bash build.sh rec swa
    bash build.sh rec vr
    bash build.sh rec vf
    bash build.sh rec wingwar
    bash build.sh rec netmerc
    bash build.sh vita

Un juego sin su código recompilado también funciona, pero mucho más lento. `build.sh norec` los quita todos. El VPK contiene código de las ROMs: solo para ti.

## Controles
Start: empezar. Select: moneda.
- Star Wars: stick izquierdo vuelo, stick derecho velocidad, R/X láser, L/O torpedo, triángulo vista.
- Virtua Racing: stick volante, R acelerar, L frenar, X/O subir/bajar marcha, cruceta vistas.
- Virtua Fighter: cruceta o stick, cuadrado guardia, X puño, O patada, triángulo guardia+puño, R puño+patada, L guardia+patada.
- Wing War: stick vuelo, R gas, X ametralladora, O misil, cuadrado humo, cruceta vistas.
- NetMerc: el stick apunta, X/R gatillo, O/L botón del pulgar, triángulo soporte del visor.

## Ajustes, menú TEST y DIP

En el menú de la app, cuadrado sobre un juego abre sus ajustes (`vita/service.h`, `ui::settings`):

- **Menú TEST** de la recreativa: dificultad, créditos, país, sonido... Abajo mueve (el SERVICE de la máquina), X elige (el TEST) y se sale por EXIT. Jugando se abre con Select+círculo. En Virtua Racing, derecha cambia el valor, y al salir hay que decir YES a guardar.
- **DIP** de la placa de mandos: sólo salen los que cambian algo a la vista (son de desarrollo). Star Wars y Wing War no tienen ninguno.
- **Borrar** lo guardado de ese juego.

Se guarda en `ux0:data/model1/<juego>.sav` (EEPROM y RAM con pila) y `<juego>.dip`: al cambiar un ajuste, al salir del TEST y cada minuto. Con `demo.txt` no se lee ni se guarda nada. `tests/service_test.cpp` lo prueba en el PC.

## La GPU

En el modo nativo la imagen la pinta el chip gráfico (`vita/gpu_out.h`: lo que se le pide; `vita/gpu_picture.inl`: cómo se traduce la imagen; `vita/gxm.h`: sceGxm; `vita/gxp.h`: los shaders de vita2d). Las capas son texturas que él mezcla; los fondos que se desplazan (Virtua Racing, Virtua Fighter) los guarda enteros y sólo los coloca, fila a fila, en vez de rehacerlos en cada imagen; y los polígonos son trapecios con los mismos bordes que el relleno por CPU. La CPU sigue preparando el 3D, ensanchando lo que cambia de las capas y calculando las esquinas.

- **Select+R** cambia entre GPU y CPU jugando, sólo en el modo nativo; un aviso abajo dice cuál dibuja. La imagen es casi la misma (el cielo, algo más suave con la GPU): lo que cambia es la fluidez.
- Al arrancar dibuja una imagen de prueba y la comprueba. Si no sale bien (y entonces guarda `gpu_test.raw`, y Select+R la activa igualmente), o si la vez anterior la app se cayó probándola (`gpu.try`), esa vez pinta la CPU, y `perf.txt` lo dice ("Graphics chip").
- `tests/gpu_soft.h` hace de GPU en el PC: `GPU=1` y `GPU=2` en `game_test ... pic` guardan las imágenes de cada camino para compararlas. Sólo cambian píxeles sueltos en los bordes, y los fondos que se desplazan, que salen algo más suaves. Los otros dos modos de pantalla y los extras del repo los pinta la CPU.

## Núcleos
0: placa principal (V60, coprocesador 3D), las capas 2D y una copia de la lista 3D. 1 y 2: con esa copia preparan el 3D (repartido por objetos) y dibujan la imagen, mientras el juego calcula el fotograma siguiente. Sonido: en el 3 si el sistema lo permite; si no, en el 2, con prioridad sobre el dibujo. Quien tiene que esperar a otro ayuda a dibujar. La velocidad del juego va antes que las imágenes: si no da tiempo, se salta alguna.

## Memoria
En la consola lo lento es la memoria (unos 150 MB/s de lectura y otros tantos de escritura por núcleo), no las cuentas. Por eso:
- Cada fila de una capa 2D sabe qué trozos de 8 píxeles tienen algo: borrar, dibujar, comparar, ampliar y poner sólo pasan por ahí.
- Los fondos opacos no se guardan como imagen: se apunta de dónde sale cada fila y la fabrica, en su caché, el hilo que la pinta.
- Lo que queda tapado por una capa opaca no se dibuja.

`tests/memsim.sh` cuenta en PC los megabytes que mueve cada imagen, línea por línea, imitando las cachés de la Vita (ni los tiempos del PC ni los de Vita3K lo enseñan). Por ejemplo `memsim.sh build` y luego `memsim.sh swa 2700-2760`.

## Archivos
- `vita/`: la app, los hilos de sonido e imagen (`picture_async.inl`), el modo nativo y los fondos (`picture_fit.inl`), el nivel de detalle (`detail.h`), sincronización y corrutinas ARM.
- `games/`: NetMerc, que no está en el repo original (su lista de ROMs, sus controles y el mapa de su código).
- `vita/emit_fast.py` y `rec_fast.h`: el C++ de la V60, con la memoria por tabla de páginas y saltándose las vueltas de los bucles de espera (el reloj queda igual que dándolas); `vita/tgp_rec.py` y `tgp_rec.inl`: el del coprocesador 3D (TGP). Los usa `build.sh rec`; si el programa no coincide con el de la ROM, el TGP vuelve solo al intérprete.
- `patches/apply.py`: cambios sobre el repo original; `tests/prep.sh` los aplica a una copia limpia.
- `tests/`: pruebas en PC (`run_pc.sh`), el juego real comparado fotograma a fotograma (`run_game.sh swa 9000`; `TSAN=1 build.sh pc` y `game_tsan ... picint` buscan choques entre hilos) y en una copia de Vita3K (`vita3k.ps1`).
- `upstream/`: copia limpia del repo original. Para rehacer el código de trabajo, en WSL: `bash tests/prep.sh "$PWD" "$PWD/upstream"`.

## Aspecto de la app

Sigue el estilo de SEGAEMU (colores, letra y disposición). Las imágenes salen de `vita/ui/arte.py` (`python arte.py`: escribe los `.z`/`.f` y `sce_sys/`) y el menú está en `vita/ui.h`. Las fotos de los juegos, en `vita/ui/fotos`, son capturas propias a 960x544.
