PSP_SRC := src/psp
# Each PSP test has a private output tree and replaces the normal entry point.
# Keep both fields together so a new BENCH cannot overwrite the navigator.
BENCH_1  := build/bench-vector           tests/bench_psp.c
BENCH_2  := build/bench-russia           tests/test_russia_psp.c
BENCH_3  := build/bench-borders          tests/test_borders_psp.c
BENCH_4  := build/bench-ferries          tests/test_ferries.c
BENCH_5  := build/options-rail/psp       tests/test_rail.c
BENCH_6  := build/options-car/psp        tests/test_road_options.c
BENCH_7  := build/surface/tests/psp      tests/test_surface.c
BENCH_8  := build/timetable/tests/psp    tests/test_timetable.c
BENCH_9  := build/international/test/psp tests/test_international.c
BENCH_10 := build/waypoints/test/psp     tests/test_waypoints.c
BENCH_11 := build/waypoints/editor/psp   tests/test_waypoint_editor.c
BENCH_12 := build/lastmile/bench/psp     tests/test_last_mile.c
BENCH_13 := build/settings/bench/psp     tests/test_settings_psp.c
BENCH_14 := build/parking/bench/psp      tests/test_parking.c
BENCH_15 := build/parts/psp              tests/test_part_routes.c
BENCH_16 := build/switch/psp             tests/test_map_switch_psp.c
BENCH_17 := build/road6-test/psp         tests/test_road6.c

BUILD := build/psp-vector
BENCH_PROFILE := $(BENCH_$(BENCH))
ifneq ($(BENCH_PROFILE),)
BUILD := $(word 1,$(BENCH_PROFILE))
BENCH_MAIN := $(word 2,$(BENCH_PROFILE))
endif
ifeq ($(BENCH),16)
LDFLAGS += -Wl,--wrap=fopen,--wrap=fclose
endif

OBJDIR := $(BUILD)/obj
TARGET := $(OBJDIR)/navigator
INCDIR := $(PSP_SRC)/include
PSP_OBJS := app/main.o app/input.o nav/nav.o nav/reacquire.o nav/maneuver.o search/address.o \
            search/search.o ui/ui.o ui/route_layer.o ui/search_panel.o ui/draw.o ui/gps_panel.o map/view.o \
            nav/heading.o ui/theme.o ui/solar.o ui/font.o gps/gps.o \
            gps/gps_imports.o audio/voice.o audio/player.o map/map.o map/map_io.o nav/route.o \
            nav/region_route.o map/region_tiles.o map/vector.o map/catalog.o ui/map_menu.o \
            nav/journey.o nav/borders.o app/settings.o ui/settings_panel.o search/places.o search/saved.o \
            ui/place_panel.o ui/coordinate_panel.o app/standby.o gps/receiver.o gps/receiver_thread.o gps/gps_cache.o gps/gps_aid.o \
            map/captions.o search/street_names.o search/translit.o app/lang.o ui/font_ui.o
OBJS := $(addprefix $(OBJDIR)/,$(PSP_OBJS))
OBJDIRS := $(sort $(patsubst %/,%,$(dir $(OBJS))))

CFLAGS = -O2 -G0 -Wall -Wextra -std=gnu11 -finput-charset=UTF-8 -fexec-charset=UTF-8
LIBS = -lpsprtc -lpspusb -lpsppower -lpspaudio -lz -lm
BUILD_PRX = 1
PSP_FW_VERSION = 660
PSP_EBOOT_TITLE = GPS Vector
PSP_EBOOT = $(BUILD)/GPS_APP/EBOOT.PBP
PSP_EBOOT_SFO := $(OBJDIR)/PARAM.SFO
PSP_EBOOT_ICON = assets/icon.png
EXTRA_TARGETS = $(PSP_EBOOT)
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

# cmd.exe also has a mkdir built-in, but only the SDK utility supports -p.
ifeq ($(OS),Windows_NT)
MKDIR := mkdir.exe
else
MKDIR := mkdir
endif

# The bundled MinPSPW GNU Make 3.79 lacks order-only prerequisites.
$(BUILD)/dirs.stamp: Makefile
	@$(MKDIR) -p $(OBJDIRS) $(BUILD)/GPS_APP
	@echo ready > $@

$(OBJS): $(BUILD)/dirs.stamp $(wildcard $(PSP_SRC)/include/*.h)
$(OBJDIR)/%.o: $(PSP_SRC)/%.c
	$(CC) $(CFLAGS) -c $< -o $@
$(OBJDIR)/%.o: $(PSP_SRC)/%.S
	$(AS) $(ASFLAGS) -c $< -o $@

ifneq ($(BENCH_PROFILE),)
$(OBJDIR)/app/main.o: $(BENCH_MAIN) $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
$(OBJDIR)/nav/route.o: $(PSP_SRC)/nav/parking.inc
$(OBJDIR)/nav/journey.o: $(PSP_SRC)/nav/waypoints.inc
$(OBJDIR)/app/main.o: $(PSP_SRC)/app/waypoint_editor.inc
$(OBJDIR)/ui/ui.o $(OBJDIR)/ui/route_layer.o $(OBJDIR)/ui/search_panel.o: $(PSP_SRC)/ui/ui_internal.h
$(OBJDIR)/nav/region_route.o: $(PSP_SRC)/nav/road_options.inc $(PSP_SRC)/nav/rail.inc $(PSP_SRC)/nav/timetable.inc $(PSP_SRC)/nav/rail_clock.inc $(PSP_SRC)/nav/map_updates.inc $(PSP_SRC)/nav/road_closures.inc
$(OBJDIR)/ui/font_ui.o: assets/font_ui.bin
$(OBJDIR)/ui/font.o: assets/font.bin
$(PSP_EBOOT): $(PSP_EBOOT_ICON)
$(PSP_EBOOT_SFO): $(BUILD)/dirs.stamp
