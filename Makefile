CXX := g++
CPPFLAGS := -Isrc -DUNICODE -D_UNICODE
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -MMD -MP -ffunction-sections -fdata-sections
LDLIBS := -lgdiplus -lgdi32 -luser32 -lcomctl32 -lcomdlg32 -lshell32 -ldwmapi -lwinhttp -lws2_32 -lcrypt32 -lbcrypt -lpsapi -lshlwapi -lole32 -ladvapi32
LDFLAGS := -Wl,--gc-sections -static -s
sources := $(wildcard src/*.cpp)
objects := $(patsubst src/%.cpp,build/%.o,$(sources))

.PHONY: all test examples bench
all: build/SpotiLite.exe

build/SpotiLite.exe: $(objects) build/app_res.o
	$(CXX) -mwindows -municode $(LDFLAGS) $^ $(LDLIBS) -o $@

build/%.o: src/%.cpp Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/app_res.o: src/app.rc src/app.ico src/app.manifest
	windres -I src $< -O coff -o $@

build/test_%.o: tests/test_%.cpp Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG -c $< -o $@

build/test_core.exe: build/test_core.o build/config.o build/http_client.o build/soloist_manager.o build/ws_client.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/test_jobs.exe: build/test_jobs.o build/config.o build/soloist_manager.o build/spotify_api.o build/ws_client.o build/http_client.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/test_window.o: CXXFLAGS += -fno-access-control
build/test_config.o: src/config.cpp Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DSPOTILITE_TEST_CONFIG -c $< -o $@

build/test_http.exe: build/test_http.o build/http_client.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/test_window.exe: build/test_window.o build/test_config.o $(filter-out build/main.o build/config.o,$(objects)) build/app_res.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

test: build/test_core.exe build/test_jobs.exe build/test_window.exe build/test_http.exe
	./build/test_core.exe
	./build/test_jobs.exe
	./build/test_window.exe
	./build/test_http.exe

bench: build/test_window.exe
	./build/test_window.exe --bench

build/render_examples.o: tests/render_examples.cpp Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG -fno-access-control -c $< -o $@

build/render_examples.exe: build/render_examples.o build/renderer.o build/mini_player.o build/full_player.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

examples: build/render_examples.exe
	./build/render_examples.exe

-include $(wildcard build/*.d)
