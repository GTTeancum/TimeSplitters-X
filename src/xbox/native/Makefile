# Invoke from the repository root with make -f src/xbox/native/Makefile
XBOX := src/xbox
OUT := build/xbox/native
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
FLAGS = -O2 -std=c++20 -mfpmath=sse -fms-compatibility-version=19.29 -DXBOX -DPLATFORM_XBOX=1 -DTSX_TITLE \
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
FP20   := $(NXDK_DIR)/tools/fp20compiler/fp20compiler.exe
SHADERS := $(OUT)/gen/shaders
PS_VARIANTS := untextured modulate modulate_tcc decal decal_tcc highlight highlight_tcc \
               modulate_tcc_unit decal_tcc_unit highlight_tcc_unit
PS_DEFINES_untextured    := -DGS_UNTEXTURED
PS_DEFINES_modulate      := -DGS_MODULATE
PS_DEFINES_modulate_tcc  := -DGS_MODULATE -DGS_TCC
PS_DEFINES_decal         := -DGS_DECAL
PS_DEFINES_decal_tcc     := -DGS_DECAL -DGS_TCC
PS_DEFINES_highlight     := -DGS_HIGHLIGHT
PS_DEFINES_highlight_tcc := -DGS_HIGHLIGHT -DGS_TCC
# Textures whose one alpha bit stands for GS 0x80 (DXT1, A1R5G5B5).
PS_DEFINES_modulate_tcc_unit  := -DGS_MODULATE -DGS_TCC -DGS_UNIT_ALPHA
PS_DEFINES_decal_tcc_unit     := -DGS_DECAL -DGS_TCC -DGS_UNIT_ALPHA
PS_DEFINES_highlight_tcc_unit := -DGS_HIGHLIGHT -DGS_TCC -DGS_UNIT_ALPHA
XF_DEFINES_skin := -DXF_LIT -DXF_SKIN
XF_DEFINES_plain :=
XF_DEFINES_lit   := -DXF_LIT
XF_DEFINES_env   := -DXF_ENV
NATIVE_VERTEX := $(foreach v,actor room billboard,$(SHADERS)/$(v).inl)
$(NATIVE_VERTEX): $(SHADERS)/%.inl: $(XBOX)/native/%.vs.cg
	@mkdir -p $(dir $@)
	@$(CGC) -profile vp20 -o $@.vp $< > /dev/null && $(VP20) $@.vp > $@ && rm -f $@.vp

$(SHADERS)/gs_xf_%.inl: $(XBOX)/shaders/gs_xf.vs.cg
	@mkdir -p $(dir $@)
	@echo "[ CG      ] $(notdir $@)"
	@$(CGC) -profile vp20 $(XF_DEFINES_$*) -o $@.vp $< > /dev/null && $(VP20) $@.vp > $@ && rm -f $@.vp

$(SHADERS)/gs_ps_%.inl: $(XBOX)/shaders/gs.ps.cg
	@mkdir -p $(dir $@)
	@echo "[ CG      ] $(notdir $@)"
	@$(CGC) -profile fp20 $(PS_DEFINES_$*) -o $@.fp $< > /dev/null && $(FP20) $@.fp > $@ && rm -f $@.fp

VERTEX := $(foreach v,plain env lit skin,$(SHADERS)/gs_xf_$(v).inl) $(NATIVE_VERTEX)
PIXEL := $(foreach v,$(PS_VARIANTS),$(SHADERS)/gs_ps_$(v).inl)
$(VERTEX) $(PIXEL): $(XBOX)/native/Makefile | $(OUT)/tmp
$(OBJ)/native/geometry.obj: $(VERTEX)
$(OBJ)/native/material.obj: $(PIXEL)
$(OUT)/main.exe: $(OBJECTS)
	@printf '%s\n' $(patsubst $(OUT)/%,%,$(OBJECTS)) $(NXDK_LIBS) \
	    '"$(XDK_LIB_DIR)/dsound.lib"' '"$(XDK_LIB_DIR)/libcmt.lib"' > $(OUT)/link.rsp
	@cd $(OUT) && nxdk-link -include:_automount_d_drive -stack:0x40000 -map:main.map -out:main.exe @link.rsp

CXBE := $(NXDK_DIR)/tools/cxbe/cxbe.exe
XBOX_TITLE_ID := 0x54530001
DASH_ASSETS := $(addprefix $(XBOX)/assets/,TitleMeta.xbx TitleImage.xbx SaveImage.xbx)
$(OUT)/default.xbe: $(OUT)/main.exe $(DASH_ASSETS) $(XBOX)/tools/patch_xbe_metadata.py $(XBOX)/tools/insert_xbe_dashboard_assets.py
	@$(CXBE) -OUT:$@.tmp -TITLE:TimeSplitters-X $< > /dev/null
	@python -I -B $(XBOX)/tools/patch_xbe_metadata.py --xbe $@.tmp --title-id $(XBOX_TITLE_ID)
	@python -I -B $(XBOX)/tools/insert_xbe_dashboard_assets.py --xbe $@.tmp --title-info $(XBOX)/assets/TitleMeta.xbx \
	    --title-image $(XBOX)/assets/TitleImage.xbx --save-image $(XBOX)/assets/SaveImage.xbx
	@mv -f $@.tmp $@
