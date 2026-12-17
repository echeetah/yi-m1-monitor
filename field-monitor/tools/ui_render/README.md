# ui_render — интерфейс монитора в PNG без прибора

Рисует настоящий `app/monitor/Ui.cpp` для набора состояний (см. `ui_render.cpp`).
Нужно Qt6 Gui, поэтому собирается на Pi5 в chroot Alpine, как приложение.

```sh
scp tools/ui_render/ui_render.cpp app/monitor/{Ui.cpp,Ui.h,Settings.h,Crops.h} \
    build/out/fonts/*.ttf pi5:~/build/uirender/
ssh pi5 "sudo mkdir -p ~/build/alpine-dev/work/uirender && \
         sudo cp ~/build/uirender/* ~/build/alpine-dev/work/uirender/ && \
         sudo chroot ~/build/alpine-dev /bin/sh -c 'cd /work/uirender && \
           g++ -std=c++17 -fPIC -O1 ui_render.cpp Ui.cpp -o ui_render \
             \$(pkg-config --cflags --libs Qt6Gui) && \
           QT_QPA_PLATFORM=offscreen ./ui_render out /work/uirender'"
scp 'pi5:~/build/alpine-dev/work/uirender/out/*.png' tools/ui_render/out/
```

Аргументы программы: каталог вывода и каталог со шрифтами JetBrains Mono.

Не воспроизводится: кадр камеры, затемнение вне рамки, шейдеры, ход
подключения (рисует `MonitorWindow`). Подробности — `DESIGN_REVIEW_01_screens.md`.

## Проверка hit() без прибора

`ui_hit_test.cpp` сканирует экран и проверяет, какие действия возвращает `Ui::hit`
(сейчас: недоступная строка панели не закрывает панель). Сборка рядом с `ui_render`:

```sh
g++ -std=c++17 -fPIC ui_hit_test.cpp Ui.cpp -o ui_hit_test $(pkg-config --cflags --libs Qt6Gui)
./ui_hit_test
```
