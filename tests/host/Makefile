# Host-side unit tests (no macOS SDK needed).  Validates the shared IPC /
# codec headers: struct sizes and field offsets of the SOF IPC3 messages and
# the codec register tables.
#
#   make -C tests/host          # build + run
#   make -C tests/host clean

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter
TARGET    = test_ipc

all: check
	$(CXX) $(CXXFLAGS) -o $(TARGET) test_ipc.cpp
	./$(TARGET)

$(TARGET): test_ipc.cpp ../../kext/RedrixSOFAudio/SofIpc.hpp ../../kext/RedrixSOFAudio/RedrixCodecs.hpp
	$(CXX) $(CXXFLAGS) -o $(TARGET) test_ipc.cpp

# syntax-check the kext against the IOKit stub (needs clang or g++)
check:
	sh ./syntax-check.sh

clean:
	rm -f $(TARGET)

.PHONY: all check clean
