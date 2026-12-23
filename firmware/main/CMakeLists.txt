file(GLOB THEME_FONTS ${CMAKE_CURRENT_LIST_DIR}/../../ui/fonts/font_*_*.c)
idf_component_register(SRCS main.c ble.c debug.c ota.c photos.c ../../ui/face.c ../../ui/imu.c ../../ui/bib.c ../../ui/doodle.c ../../ui/pet.c ../../ui/play.c ../../ui/shell.c ../../ui/apps.c ../../ui/voice.c
                            ../../ui/theme.c ../../ui/phone.c ../../ui/call_icons.c ../../ui/mic.c ../../ui/maze.c ../../ui/weather.c ../../ui/todo.c ../../ui/qr.c ../../ui/gallery.c ../../ui/friend.c ../../ui/games.c ../../ui/ask.c ../../ui/alarm.c ../../ui/cal.c ../../ui/day.c ../../ui/lang.c ${THEME_FONTS}
                       INCLUDE_DIRS ../../ui)
# the face renderer: its per-pixel loop in IRAM (FACE_HOT); no errno from the little libm it still calls
set_source_files_properties(../../ui/face.c PROPERTIES COMPILE_OPTIONS "-fno-math-errno;-O2"
                            COMPILE_DEFINITIONS "FACE_HOT=__attribute__((section(\".iram1.face\")))")
