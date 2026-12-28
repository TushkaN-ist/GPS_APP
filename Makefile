PSP_SRC := src/psp
BUILD := build/psp-vector
ifeq ($(BENCH),1)
BUILD := build/bench-vector
endif
ifeq ($(BENCH),2)
BUILD := build/bench-russia
endif
ifeq ($(BENCH),3)
BUILD := build/bench-borders
endif
ifeq ($(BENCH),4)
BUILD := build/bench-ferries
endif
ifeq ($(BENCH),5)
BUILD := build/options-rail/psp
endif
ifeq ($(BENCH),6)
BUILD := build/options-car/psp
endif
ifeq ($(BENCH),7)
BUILD := build/surface/tests/psp
endif
ifeq ($(BENCH),8)
BUILD := build/timetable/tests/psp
endif
ifeq ($(BENCH),9)
BUILD := build/international/test/psp
endif
ifeq ($(BENCH),10)
BUILD := build/waypoints/test/psp
endif
ifeq ($(BENCH),11)
BUILD := build/waypoints/editor/psp
endif
ifeq ($(BENCH),12)
BUILD := build/lastmile/bench/psp
endif
ifeq ($(BENCH),13)
BUILD := build/settings/bench/psp
endif
ifeq ($(BENCH),14)
BUILD := build/parking/bench/psp
endif
OBJDIR := $(BUILD)/obj
TARGET := $(OBJDIR)/navigator
INCDIR := $(PSP_SRC)/include
PSP_OBJS := app/main.o nav/nav.o nav/reacquire.o nav/maneuver.o search/address.o \
            search/search.o ui/ui.o ui/draw.o ui/gps_panel.o map/view.o \
            nav/heading.o ui/theme.o ui/solar.o ui/font.o gps/gps.o \
            gps/gps_imports.o audio/voice.o audio/player.o map/map.o nav/route.o \
            nav/region_route.o map/region_tiles.o map/vector.o map/catalog.o ui/map_menu.o \
            nav/journey.o nav/borders.o app/settings.o ui/settings_panel.o search/places.o search/saved.o \
            ui/place_panel.o ui/coordinate_panel.o app/standby.o gps/receiver.o gps/gps_cache.o gps/gps_aid.o \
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

ifeq ($(BENCH),1)
$(OBJDIR)/app/main.o: tests/bench_psp.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),2)
$(OBJDIR)/app/main.o: tests/test_russia_psp.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),3)
$(OBJDIR)/app/main.o: tests/test_borders_psp.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),4)
$(OBJDIR)/app/main.o: tests/test_ferries.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),5)
$(OBJDIR)/app/main.o: tests/test_rail.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),6)
$(OBJDIR)/app/main.o: tests/test_road_options.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),7)
$(OBJDIR)/app/main.o: tests/test_surface.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),8)
$(OBJDIR)/app/main.o: tests/test_timetable.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),9)
$(OBJDIR)/app/main.o: tests/test_international.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),10)
$(OBJDIR)/app/main.o: tests/test_waypoints.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),11)
$(OBJDIR)/app/main.o: tests/test_waypoint_editor.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),12)
$(OBJDIR)/app/main.o: tests/test_last_mile.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),13)
$(OBJDIR)/app/main.o: tests/test_settings_psp.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
ifeq ($(BENCH),14)
$(OBJDIR)/app/main.o: tests/test_parking.c $(PSP_SRC)/app/main.c
	$(CC) $(CFLAGS) -c $< -o $@
endif
$(OBJDIR)/nav/route.o: $(PSP_SRC)/nav/parking.inc
$(OBJDIR)/nav/journey.o: $(PSP_SRC)/nav/waypoints.inc
$(OBJDIR)/app/main.o: $(PSP_SRC)/app/waypoint_editor.inc
$(OBJDIR)/nav/region_route.o: $(PSP_SRC)/nav/road_options.inc $(PSP_SRC)/nav/rail.inc $(PSP_SRC)/nav/timetable.inc $(PSP_SRC)/nav/rail_clock.inc
$(OBJDIR)/ui/font_ui.o: assets/font_ui.bin
$(OBJDIR)/ui/font.o: assets/font.bin
$(PSP_EBOOT): $(PSP_EBOOT_ICON)
$(PSP_EBOOT_SFO): $(BUILD)/dirs.stamp
