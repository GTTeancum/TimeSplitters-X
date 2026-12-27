# Invoke from the repository root with make -f src/xbox/native/Makefile
XBOX := src/xbox
# The installer consumes the normal player build. Opt into scripted
# measurement with HARNESS=1, using an independent object and XBE tree.
ifeq ($(HARNESS),1)
OUT := build/xbox/native-bench
HARNESS_FLAGS := -DTSX_HARNESS
else
OUT := build/xbox/native
endif
OBJ := $(OUT)/obj
NXDK_DIR ?= /c/nxdk
XDK_LIB_DIR ?= C:/XDK/Xbox/lib
export NXDK_DIR
export TMPDIR := $(abspath $(OUT)/tmp)
export TEMP := $(shell cygpath -m $(TMPDIR))
export TMP := $(TEMP)
export PYTHONDONTWRITEBYTECODE := 1
.DELETE_ON_ERROR:
.DEFAULT_GOAL := title
.PHONY: title
title: $(OUT)/default.xbe

# Only native game code and the display, synchronization and logging support.
CPP := $(wildcard $(XBOX)/native/*.cpp) $(XBOX)/xbox_log.cpp
C := $(XBOX)/pbkit/pbkit_ts.c $(XBOX)/winapi/sync_ts.c
OBJECTS := $(patsubst $(XBOX)/%.cpp,$(OBJ)/%.obj,$(CPP)) $(patsubst $(XBOX)/%.c,$(OBJ)/%.obj,$(C))
FLAGS = $(HARNESS_FLAGS) -O2 -std=c++20 -mfpmath=sse -fms-compatibility-version=19.29 -DXBOX -DPLATFORM_XBOX=1 -DTSX_TITLE \
         -I$(NXDK_DIR)/lib/sdl/SDL2/include -I$(SHADERS)
$(OUT)/tmp:
	@mkdir -p $@
$(OBJECTS): $(XBOX)/native/Makefile | $(OUT)/tmp
$(OBJ)/%.obj: $(XBOX)/%.cpp
	@mkdir -p $(dir $@)
	@sh $(XBOX)/tools/nxdk-cxx-hosted $(FLAGS) -MMD -MF $@.d -c -o $@ $<
$(OBJ)/%.obj: $(XBOX)/%.c
	@mkdir -p $(dir $@)
	@nxdk-cc -O2 -I$(NXDK_DIR)/lib/pbkit -I$(NXDK_DIR)/lib/winapi -MMD -MF $@.d -c -o $@ $<
-include $(addsuffix .d,$(OBJECTS))

NXDK_WIN  := $(shell cygpath -m $(NXDK_DIR))
NXDK_LIBS := $(addprefix $(NXDK_WIN)/lib/, xboxkrnl/libxboxkrnl.lib libpdclib.lib winmm.lib libwinapi.lib \
    libnxdk_hal.lib libnxdk.lib libnxdk_automount_d.lib libpbkit.lib nxdk_usb.lib libxboxrt.lib libzlib.lib \
    libpng.lib libc++.lib libSDL2.lib)
CGC    := $(NXDK_DIR)/tools/cg/win/cgc.exe
VP20   := $(NXDK_DIR)/tools/vp20compiler/vp20compiler.exe
SHADERS := $(OUT)/gen/shaders
MODEL_lit := -DMODEL_LIT
MODEL_env := -DMODEL_REFLECTION
# vp20compiler emits Cg literal initializers as comments. The Xbox
# uploads only the explicit uniform rows, so reject implicit constants.
define compile_vertex
	@$(CGC) -profile vp20 $(1) -o $@.vp $< > /dev/null && \
	if grep -q '^#const ' $@.vp; then \
		echo "Unbound Cg constant in $<"; grep '^#const ' $@.vp; exit 1; \
	else $(VP20) $@.vp > $@ && rm -f $@.vp; fi
endef
NATIVE_VERTEX := $(foreach v,actor room billboard glyph pulse particle streak gunspark,$(SHADERS)/$(v).inl)
$(NATIVE_VERTEX): $(SHADERS)/%.inl: $(XBOX)/native/%.vs.cg
	@mkdir -p $(dir $@)
	$(call compile_vertex,)

$(SHADERS)/model_%.inl: $(XBOX)/native/model.vs.cg
	@mkdir -p $(dir $@)
	@echo "[ CG      ] $(notdir $@)"
	$(call compile_vertex,$(MODEL_$*))

$(SHADERS)/tile.inl: $(XBOX)/native/room.vs.cg
	@mkdir -p $(dir $@)
	$(call compile_vertex,-DMAP_LIGHTS)

$(SHADERS)/explosion.inl: $(XBOX)/native/particle.vs.cg
	@mkdir -p $(dir $@)
	$(call compile_vertex,-DEXPLOSION)

VERTEX := $(SHADERS)/explosion.inl $(foreach v,plain env lit,$(SHADERS)/model_$(v).inl) $(NATIVE_VERTEX) $(SHADERS)/tile.inl
$(VERTEX): $(XBOX)/native/Makefile | $(OUT)/tmp
$(OBJ)/native/geometry.obj: $(VERTEX)
$(OUT)/main.exe: $(OBJECTS)
	@printf '%s\n' $(patsubst $(OUT)/%,%,$(OBJECTS)) $(NXDK_LIBS) \
	    '"$(XDK_LIB_DIR)/dsound.lib"' '"$(XDK_LIB_DIR)/xapilib.lib"' '"$(XDK_LIB_DIR)/xboxkrnl.lib"' > $(OUT)/link.rsp
	@cd $(OUT) && nxdk-link -filealign:4096 -opt:ref -include:_automount_d_drive -stack:0x40000 -map:main.map -out:main.exe @link.rsp

CXBE := $(NXDK_DIR)/tools/cxbe/cxbe.exe
XBOX_TITLE_ID := 0x54530001
DASH_ASSETS := $(addprefix $(XBOX)/assets/,TitleMeta.xbx TitleImage.xbx SaveImage.xbx)
$(OUT)/default.xbe: $(OUT)/main.exe $(DASH_ASSETS) $(XBOX)/tools/patch_xbe_metadata.py $(XBOX)/tools/insert_xbe_dashboard_assets.py
	@$(CXBE) -OUT:$@.tmp -TITLE:TimeSplitters-X $< > /dev/null
	@python -I -B $(XBOX)/tools/patch_xbe_metadata.py --xbe $@.tmp --title-id $(XBOX_TITLE_ID)
	@python -I -B $(XBOX)/tools/insert_xbe_dashboard_assets.py --xbe $@.tmp --title-info $(XBOX)/assets/TitleMeta.xbx \
	    --title-image $(XBOX)/assets/TitleImage.xbx --save-image $(XBOX)/assets/SaveImage.xbx
	@mv -f $@.tmp $@
