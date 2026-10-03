PS5_HOST ?= ps5
PS5_PORT ?= 9021

ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
else
    $(error PS5_PAYLOAD_SDK is undefined)
endif

TARGET := bin/singleDPI.elf
SOURCES := source/main.cpp source/cache.cpp source/install_helper.cpp source/helper_ipc.cpp source/diagnostics.cpp source/install_helper_blob.S third_party/tiny-json/tiny-json.cpp
HELPER := bin/install-helper.elf

CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Wpedantic \
	-Iinclude -Ithird_party/tiny-json
BUILD_ID := $(shell git rev-parse --short HEAD 2>/dev/null || echo source-archive)$(if $(shell git status --porcelain --untracked-files=no 2>/dev/null),-dirty)
CXXFLAGS += -DSINGLEDPI_BUILD_ID=\"$(BUILD_ID)\"

ifeq ($(DEBUG),1)
    CXXFLAGS += -DSINGLEDPI_DEBUG_LOG
endif
LDADD := -lSceNet -lSceSystemService -lSceAppInstUtil -lkernel_sys -lpthread

.PHONY: all clean test

all: $(TARGET)

$(HELPER): source/install_helper_main.cpp source/helper_ipc.cpp source/diagnostics.cpp include/install_helper.hpp include/diagnostics.hpp include/appinst.hpp Makefile
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ source/install_helper_main.cpp source/helper_ipc.cpp source/diagnostics.cpp $(LDADD) -lSceNetCtl -lSceUserService
	$(STRIP) --strip-unneeded $@

$(TARGET): $(SOURCES) include/appinst.hpp include/cache.hpp include/install_helper.hpp include/diagnostics.hpp $(HELPER) Makefile
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(LDADD) -o $@ $(SOURCES)
	$(STRIP) --strip-unneeded $@

clean:
	rm -f $(TARGET) $(HELPER)

test: $(TARGET)
	$(PS5_DEPLOY) -h $(PS5_HOST) -p $(PS5_PORT) $(TARGET)
