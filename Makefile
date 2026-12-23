# If RACK_DIR is not defined when calling the Makefile, default to the local Rack SDK path.
RACK_DIR ?= $(HOME)/Rack-SDK

FLAGS +=
CFLAGS +=
CXXFLAGS +=

LDFLAGS +=
ifdef ARCH_MAC
	LDFLAGS += -framework CoreFoundation -framework Cocoa
endif

# Add .cpp and .mm files to the build
SOURCES += $(wildcard src/*.cpp)
SOURCES += $(wildcard src/*.mm)

# ClipboardPath.mm is macOS-only (Cocoa pasteboard); exclude it elsewhere
# (ClipboardPathStub.cpp provides the non-macOS implementation).
ifneq ($(shell uname -s),Darwin)
SOURCES := $(filter-out src/ClipboardPath.mm,$(SOURCES))
endif

DISTRIBUTABLES += res
DISTRIBUTABLES += $(wildcard LICENSE*)

include $(RACK_DIR)/plugin.mk
