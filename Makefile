CXX ?= c++
VERSION := $(shell cat VERSION)
CONFIG ?= release
OUT := build/$(CONFIG)
PROGRAM := $(OUT)/fireplace
SOURCES := src/main.cpp src/screen.cpp src/autostart.cpp src/audio.cpp src/music.cpp src/fire.cpp src/hearth.cpp src/renderer.cpp src/casino.cpp src/space.cpp src/remote.cpp src/pairings.cpp src/messages.cpp src/lettering.cpp \
           src/library.cpp src/id3.cpp src/digest.cpp src/process.cpp src/ytdlp.cpp src/video_library.cpp src/video.cpp src/slot.cpp src/purses.cpp src/visits.cpp src/cashier.cpp src/slot_sound.cpp src/mp3.cpp
OBJECTS := $(SOURCES:src/%.cpp=$(OUT)/%.o)
CPPFLAGS += $(shell sdl2-config --cflags) $(shell libpng-config --cflags)
# The server's own limit of 5 waiting connections is too low: Linux drops the others, and they try again after a second.
CXXFLAGS += -DCPPHTTPLIB_LISTEN_BACKLOG=64
CXXFLAGS += -std=c++17 -Wall -Wextra -Wpedantic -MMD -MP
LDLIBS += $(shell sdl2-config --libs) $(shell libpng-config --ldflags)
ifeq ($(shell uname -s),Darwin)
    LDLIBS += -framework OpenGL -framework CoreText -framework CoreGraphics -framework CoreFoundation
else
    OBJECTS += $(OUT)/screen_linux.o $(OUT)/output-power.o $(OUT)/virtual-pointer.o
    CPPFLAGS += -I$(OUT) $(shell pkg-config --cflags pangocairo glib-2.0 wayland-client x11 xext) -pthread
    LDLIBS += -lGLESv2 $(shell pkg-config --libs pangocairo glib-2.0 wayland-client x11 xext) -pthread
endif
ifeq ($(CONFIG),debug)
    CXXFLAGS += -O0 -g
else ifeq ($(CONFIG),sanitize)
    CXXFLAGS += -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
    LDFLAGS += -fsanitize=address,undefined
    ifeq ($(shell uname -s),Darwin)
        # Help Homebrew's SDL2 compatibility library find SDL3 under ASan.
        TEST_ENV := DYLD_LIBRARY_PATH=$(shell sdl2-config --prefix)/lib
    endif
else
    CXXFLAGS += -O3 -DNDEBUG
endif

.PHONY: all debug run test smoke sanitize clean
all: $(PROGRAM)
debug:
	$(MAKE) CONFIG=debug all
run: all
	$(PROGRAM) $(ARGS)

$(OUT):
	mkdir -p $@
ifneq ($(shell uname -s),Darwin)
POWER_XML := src/vendor/wlr-output-power-management-unstable-v1.xml
POINTER_XML := src/vendor/wlr-virtual-pointer-unstable-v1.xml
$(OUT)/output-power.h $(OUT)/output-power.c: $(POWER_XML)
$(OUT)/virtual-pointer.h $(OUT)/virtual-pointer.c: $(POINTER_XML)
$(OUT)/output-power.h $(OUT)/virtual-pointer.h: | $(OUT)
	wayland-scanner client-header $< $@
$(OUT)/output-power.c $(OUT)/virtual-pointer.c: | $(OUT)
	wayland-scanner private-code $< $@
$(OUT)/output-power.o $(OUT)/virtual-pointer.o: $(OUT)/%.o: $(OUT)/%.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
$(OUT)/screen_linux.o: $(OUT)/output-power.h $(OUT)/virtual-pointer.h
endif
$(OUT)/main.o: VERSION
$(OUT)/main.o: CPPFLAGS += -DFIREPLACE_VERSION='"$(VERSION)"'
$(OUT)/%.o: src/%.cpp | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(PROGRAM): $(OBJECTS)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(OUT)/test_fire.o: tests/test_fire.cpp | $(OUT)
	$(CXX) -Isrc $(CXXFLAGS) -c $< -o $@
$(OUT)/test_fire: $(OUT)/test_fire.o $(OUT)/fire.o $(OUT)/hearth.o
	$(CXX) $(LDFLAGS) $^ -o $@
$(OUT)/test_remote.o: tests/test_remote.cpp | $(OUT)
	$(CXX) -Isrc $(CXXFLAGS) -O0 -c $< -o $@
$(OUT)/test_remote: $(OUT)/test_remote.o $(OUT)/remote.o $(OUT)/pairings.o $(OUT)/screen.o $(OUT)/autostart.o $(OUT)/messages.o \
                    $(OUT)/music.o $(OUT)/library.o $(OUT)/id3.o $(OUT)/digest.o $(OUT)/process.o $(OUT)/ytdlp.o \
                    $(OUT)/video_library.o $(OUT)/video.o $(OUT)/slot.o $(OUT)/purses.o $(OUT)/visits.o $(OUT)/cashier.o $(OUT)/slot_sound.o $(OUT)/mp3.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_lettering.o: tests/test_lettering.cpp | $(OUT)
	$(CXX) -Isrc $(CXXFLAGS) -c $< -o $@
$(OUT)/test_lettering: $(OUT)/test_lettering.o $(OUT)/lettering.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_audio.o: tests/test_audio.cpp | $(OUT)
	$(CXX) -Isrc $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/test_audio: $(OUT)/test_audio.o $(OUT)/audio.o $(OUT)/music.o $(OUT)/library.o $(OUT)/id3.o $(OUT)/digest.o \
                   $(OUT)/video.o $(OUT)/video_library.o $(OUT)/process.o $(OUT)/slot.o $(OUT)/purses.o $(OUT)/visits.o $(OUT)/slot_sound.o $(OUT)/mp3.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_library.o: tests/test_library.cpp | $(OUT)
	$(CXX) -Isrc $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/test_library: $(OUT)/test_library.o $(OUT)/audio.o $(OUT)/music.o $(OUT)/library.o $(OUT)/id3.o $(OUT)/digest.o \
                     $(OUT)/video.o $(OUT)/video_library.o $(OUT)/process.o $(OUT)/slot.o $(OUT)/purses.o $(OUT)/visits.o $(OUT)/slot_sound.o $(OUT)/mp3.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_ytdlp.o: tests/test_ytdlp.cpp | $(OUT)
	$(CXX) -Isrc $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/test_ytdlp: $(OUT)/test_ytdlp.o $(OUT)/ytdlp.o $(OUT)/process.o $(OUT)/music.o $(OUT)/library.o $(OUT)/id3.o $(OUT)/digest.o \
                   $(OUT)/video_library.o $(OUT)/mp3.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_video.o: tests/test_video.cpp | $(OUT)
	$(CXX) -Isrc $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/test_video: $(OUT)/test_video.o $(OUT)/video.o $(OUT)/video_library.o $(OUT)/process.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/test_slot.o: tests/test_slot.cpp | $(OUT)
	$(CXX) -Isrc $(CXXFLAGS) -c $< -o $@
$(OUT)/test_slot: $(OUT)/test_slot.o $(OUT)/slot.o $(OUT)/purses.o $(OUT)/visits.o $(OUT)/slot_sound.o $(OUT)/mp3.o
	$(CXX) $(LDFLAGS) $^ -pthread -o $@
test: $(OUT)/test_fire $(OUT)/test_remote $(OUT)/test_lettering $(OUT)/test_audio $(OUT)/test_library $(OUT)/test_ytdlp $(OUT)/test_video $(OUT)/test_slot
	$(OUT)/test_fire
	$(TEST_ENV) $(OUT)/test_remote
	$(TEST_ENV) $(OUT)/test_lettering
	$(TEST_ENV) SDL_AUDIODRIVER=dummy $(OUT)/test_audio
	$(TEST_ENV) SDL_AUDIODRIVER=dummy $(OUT)/test_library
	$(TEST_ENV) $(OUT)/test_ytdlp
	$(TEST_ENV) $(OUT)/test_video
	$(OUT)/test_slot
smoke: $(PROGRAM)
	$(TEST_ENV) $(PROGRAM) --snapshot $(OUT)/wide.png --size 1434x600 --frames 10
	$(TEST_ENV) $(PROGRAM) --snapshot $(OUT)/scaled.png --size 1280x720 --max-width 960 --frames 30
	$(TEST_ENV) $(PROGRAM) --snapshot $(OUT)/colors.png --size 1434x600 --frames 240 \
	    --chemical copper:2 --chemical strontium:2 --chemical boron
	for scene in hold win crisp land golden basket wheel stampede champion crown finale points rain whack finish buckets crossed tower choir disco chop chopped table roll lucky \
	    triumph:1:0.7 triumph:2:6.3 triumph:3:10 triumph:1:10.6 triumph:4:17 triumph:2:18.5 triumph:3:19.5; do \
	    $(TEST_ENV) $(PROGRAM) --snapshot $(OUT)/slot-$$scene.png --size 1280x720 --fps 10 --frames 12 --slot $$scene || exit 1; done
sanitize:
	$(MAKE) CONFIG=sanitize test smoke
clean:
	rm -rf build
-include $(OBJECTS:.o=.d) $(OUT)/test_fire.d $(OUT)/test_remote.d $(OUT)/test_lettering.d $(OUT)/test_audio.d \
           $(OUT)/test_library.d $(OUT)/test_ytdlp.d $(OUT)/test_video.d $(OUT)/test_slot.d

ASSETS := assets/fire.frag assets/lettering.frag assets/embers.png assets/wood.png assets/slot.png assets/chicken.wav \
          assets/king-1.mp3 assets/king-2.mp3 assets/king-3.mp3 assets/king-4.mp3 \
          assets/eternal-1.mp3 assets/eternal-2.mp3 assets/eternal-3.mp3 assets/eternal-4.mp3 \
          assets/index.html assets/remote.css assets/remote.js assets/jsqr.js docs/preview.png
SPACE := $(addprefix assets/space/,alps.jpg alps-wide.jpg europe.jpg earth.jpg earth-maps.jpg moon.jpg milkyway.jpg galaxy.jpg galaxies.jpg CREDITS.txt)
ifeq ($(shell uname -s),Darwin)
APP := build/Fireplace.app/Contents
# The last 1.1 build had CFBundleVersion 2.
MAC_BUILD := $(shell awk -F. '{print $$3 + 2}' VERSION)
.PHONY: app
app: $(PROGRAM) build/Fireplace.icns
	mkdir -p $(APP)/MacOS $(APP)/Resources/assets/space
	cp $(PROGRAM) $(APP)/MacOS/fireplace
	cp $(ASSETS) $(APP)/Resources/assets
	cp $(SPACE) $(APP)/Resources/assets/space
	cp build/Fireplace.icns $(APP)/Resources/
	sed 's/@VERSION@/$(VERSION)/g; s/@BUILD@/$(MAC_BUILD)/g' macos/Info.plist > $(APP)/Info.plist
	install -m644 LICENSE $(APP)/Resources/LICENSE
	install -m644 src/vendor/httplib.LICENSE $(APP)/Resources/httplib.LICENSE
	install -m644 src/vendor/noto-emoji.LICENSE $(APP)/Resources/noto-emoji.LICENSE
	install -m644 src/vendor/jsqr.LICENSE $(APP)/Resources/jsqr.LICENSE
	sh macos/bundle.sh build/Fireplace.app

build/Fireplace.icns: macos/icon.png
	mkdir -p build/Fireplace.iconset
	@for size in 16 32 128 256 512; do \
	    name="build/Fireplace.iconset/icon_$${size}x$${size}"; \
	    sips -z $$size $$size $< --out "$$name.png" >/dev/null; \
	    double=$$((size*2)); \
	    sips -z $$double $$double $< --out "$$name@2x.png" >/dev/null; \
	done
	iconutil -c icns build/Fireplace.iconset -o $@
else
.PHONY: package deb
package: $(PROGRAM)
	mkdir -p build/fireplace/assets/space build/fireplace/docs build/fireplace/macos
	cp $(PROGRAM) build/fireplace/
	cp $(ASSETS) build/fireplace/assets/
	cp $(SPACE) build/fireplace/assets/space/
	cp macos/icon.png build/fireplace/macos/
	cp docs/artwork.md docs/features.md docs/development.md docs/preview.png \
	   docs/remote.png docs/remote-mobile.png docs/screen.png docs/messages.png docs/crackle.m4a build/fireplace/docs/
	cp VERSION README.md LICENSE $(POWER_XML) $(POINTER_XML) src/vendor/httplib.LICENSE src/vendor/noto-emoji.LICENSE src/vendor/jsqr.LICENSE build/fireplace/
	tar -C build -czf build/fireplace-linux-$(shell uname -m).tar.gz fireplace

DEBROOT := build/deb
ARCH := $(shell dpkg --print-architecture)
deb: $(PROGRAM)
	install -d $(DEBROOT)/DEBIAN $(DEBROOT)/usr/lib/fireplace/assets/space
	sed 's/@ARCH@/$(ARCH)/; s/@VERSION@/$(VERSION)/' linux/control > $(DEBROOT)/DEBIAN/control
	install -m755 $(PROGRAM) $(DEBROOT)/usr/lib/fireplace/fireplace
	install -m644 $(ASSETS) $(DEBROOT)/usr/lib/fireplace/assets/
	install -m644 $(SPACE) $(DEBROOT)/usr/lib/fireplace/assets/space/
	install -Dm644 $(POWER_XML) $(DEBROOT)/usr/share/doc/fireplace/$(notdir $(POWER_XML))
	install -Dm644 $(POINTER_XML) $(DEBROOT)/usr/share/doc/fireplace/$(notdir $(POINTER_XML))
	install -Dm644 LICENSE $(DEBROOT)/usr/share/doc/fireplace/copyright
	install -Dm644 src/vendor/httplib.LICENSE $(DEBROOT)/usr/share/doc/fireplace/httplib.LICENSE
	install -Dm644 src/vendor/noto-emoji.LICENSE $(DEBROOT)/usr/share/doc/fireplace/noto-emoji.LICENSE
	install -Dm644 src/vendor/jsqr.LICENSE $(DEBROOT)/usr/share/doc/fireplace/jsqr.LICENSE
	install -Dm644 linux/fireplace.desktop $(DEBROOT)/usr/share/applications/fireplace.desktop
	install -Dm644 macos/icon.png $(DEBROOT)/usr/share/pixmaps/fireplace.png
	dpkg-deb --root-owner-group --build $(DEBROOT) build/fireplace-$(ARCH).deb
endif
