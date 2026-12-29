# Model 1 en PS Vita

Adaptación a PS Vita de [model1-recomps](https://github.com/svera/model1-recomps), la recompilación de los juegos de la placa Sega Model 1. Una sola app para Star Wars Arcade, Virtua Racing, Virtua Fighter, Wing War y NetMerc.

**Aquí no hay nada de Sega:** ni ROMs, ni código sacado de ellas, ni capturas, ni un VPK hecho. Cada cual compila el suyo con las ROMs de sus propias placas.

## Qué hay

- **La app de Vita** (`vita/`): menú, ajustes, menú TEST de la recreativa, DIP, guardado y controles.
- **Imagen a 960x544**, la de la pantalla, dibujada por el chip gráfico (sceGxm) o, de respaldo, por la CPU.
- **Reparto entre núcleos**: el juego en uno, y el sonido, la preparación del 3D y el dibujo en los demás.
- **Recompiladores** de la V60 y del coprocesador 3D (TGP) a C++ pensado para la Vita (`vita/emit_fast.py`, `vita/tgp_rec.py`).
- **NetMerc** (`games/`), que no está en el repo original.
- **Pruebas en PC** (`tests/`): el juego comparado fotograma a fotograma, choques entre hilos y megabytes movidos por imagen.

El repo original no está copiado: `patches/apply.py` guarda sólo los cambios que se le hacen.

## Estado

Medido en una Vita a 444 MHz, Virtua Racing y Star Wars van al 95-101 % de su velocidad. Con el chip gráfico, Virtua Racing se ve casi siempre entre 35 y 47 imágenes por segundo (con la CPU eran unas 20 en carrera; la recreativa da 57,5). Star Wars en vuelo, Virtua Fighter, Wing War y NetMerc están pendientes de medir con él.

## Compilar

En Linux o WSL, con [vitasdk](https://vitasdk.org) en `~/vitasdk-outrun` (o un enlace con ese nombre), g++ y python3:

    git clone https://github.com/svera/model1-recomps upstream
    git -C upstream checkout 5fec9fb
    bash tests/prep.sh "$PWD" "$PWD/upstream"

Pon tus zips en `roms/`, recompila los juegos que tengas (`swa`, `vr`, `vf`, `wingwar`) y haz el VPK:

    bash build.sh rec swa
    bash build.sh vita

Lo que falta aquí a propósito:

- **Fotos del menú**: sin ellas el hueco sale vacío. Para tenerlas, pon tus capturas en `vita/ui/fotos/<juego>.png` y ejecuta `python vita/ui/arte.py`.
- **Mapa del código de NetMerc** (`games/netmerc_map.txt`), sacado de su ROM. Sin él, `build.sh rec netmerc` no se puede usar y NetMerc funciona con el intérprete, más lento.

El manual completo (zips, controles, ajustes y cómo está hecho) está en [LEEME.md](LEEME.md).

## Créditos

Los autores y las licencias de lo que se usa están en [CREDITOS.md](CREDITOS.md). Sin relación con Sega; los nombres de los juegos son de sus dueños.
