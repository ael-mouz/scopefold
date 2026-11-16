# ==========================================================================
# Tinky Winky - C implementation, NMAKE build file
#
# The subject requires NMAKE, CL, and the flags /Wall /WX.
#
# Layout: two shared modules (tinky, config) compiled once and linked into both
# binaries, plus one translation unit per binary.
#
#   nmake /f Makefile          build build\svc.exe and build\winkey.exe
#   nmake /f Makefile test     build and run the tests
#   nmake /f Makefile clean    delete build\
#   nmake /f Makefile re       clean, then build
# ==========================================================================

OUT = build
SRC = src

CC   = cl.exe
LINK = link.exe

# /Wall /WX as required. The /wd switches only silence code generation notes and
# SDK header noise, never a defect in this project:
#   4668  undefined preprocessor symbol (raised inside the Windows SDK)
#   4710  function not inlined
#   4711  inline function not expanded
#   4820  structure padding added
#   4514  unreferenced inline function removed
#   5045  Spectre mitigation notice (only meaningful with /Qspectre)
CFLAGS  = /nologo /c /Wall /WX /O2 /MT /GS /utf-8 /I"$(SRC)" \
          /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS \
          /wd4514 /wd4668 /wd4710 /wd4711 /wd4820 /wd5045
LDFLAGS = /nologo /SUBSYSTEM:CONSOLE /ENTRY:wmainCRTStartup /DYNAMICBASE /NXCOMPAT
LIBS    = advapi32.lib user32.lib kernel32.lib

all: $(OUT)\svc.exe $(OUT)\winkey.exe

$(OUT):
	@if not exist "$(OUT)" mkdir "$(OUT)"

# ---- shared modules -------------------------------------------------------

$(OUT)\tinky.obj: $(SRC)\tinky.c $(SRC)\tinky.h $(OUT)
	$(CC) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\tinky.c

$(OUT)\config.obj: $(SRC)\config.c $(SRC)\config.h $(SRC)\tinky.h $(OUT)
	$(CC) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\config.c

# ---- binaries -------------------------------------------------------------

$(OUT)\svc.obj: $(SRC)\svc.c $(SRC)\config.h $(SRC)\tinky.h $(OUT)
	$(CC) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\svc.c

$(OUT)\winkey.obj: $(SRC)\winkey.c $(SRC)\config.h $(SRC)\tinky.h $(OUT)
	$(CC) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\winkey.c

$(OUT)\svc.exe: $(OUT)\svc.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\svc.exe" $** $(LIBS)

$(OUT)\winkey.exe: $(OUT)\winkey.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\winkey.exe" $** $(LIBS)

# ---- tests ----------------------------------------------------------------

$(OUT)\config_test.obj: tests\config_test.c $(SRC)\config.h $(SRC)\tinky.h $(OUT)
	$(CC) $(CFLAGS) /Fo"$(OUT)\\" tests\config_test.c

$(OUT)\config_test.exe: $(OUT)\config_test.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\config_test.exe" $** $(LIBS)

test: $(OUT)\config_test.exe
	$(OUT)\config_test.exe

clean:
	@if exist "$(OUT)" rmdir /s /q "$(OUT)"

re: clean all
