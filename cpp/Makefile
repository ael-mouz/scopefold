# ==========================================================================
# Tinky Winky - C++ implementation, NMAKE build file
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

CXX  = cl.exe
LINK = link.exe

# /Wall /WX as required. The /wd list is longer than the C one because C++ /Wall
# also reports SDK header noise; each entry is a code generation or header note,
# never a defect in this project:
#   4668  undefined preprocessor symbol (raised inside the Windows SDK)
#   4710  function not inlined
#   4711  inline function not expanded
#   4820  structure padding added
#   4514  unreferenced inline function removed
#   4865  enum underlying type changes under /Zc:enumTypes (SDK headers)
#   5039  potentially throwing function passed to extern "C" (SDK headers)
#   5045  Spectre mitigation notice (only meaningful with /Qspectre)
CFLAGS  = /nologo /c /std:c++20 /EHsc /Wall /WX /O2 /MT /GS /utf-8 /I"$(SRC)" \
          /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS \
          /wd4514 /wd4668 /wd4710 /wd4711 /wd4820 /wd4865 /wd5039 /wd5045
LDFLAGS = /nologo /SUBSYSTEM:CONSOLE /ENTRY:wmainCRTStartup /DYNAMICBASE /NXCOMPAT
LIBS    = advapi32.lib user32.lib kernel32.lib

all: $(OUT)\svc.exe $(OUT)\winkey.exe

$(OUT):
	@if not exist "$(OUT)" mkdir "$(OUT)"

# ---- shared modules -------------------------------------------------------

$(OUT)\tinky.obj: $(SRC)\tinky.cpp $(SRC)\tinky.hpp $(OUT)
	$(CXX) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\tinky.cpp

$(OUT)\config.obj: $(SRC)\config.cpp $(SRC)\config.hpp $(SRC)\tinky.hpp $(OUT)
	$(CXX) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\config.cpp

# ---- binaries -------------------------------------------------------------

$(OUT)\svc.obj: $(SRC)\svc.cpp $(SRC)\config.hpp $(SRC)\tinky.hpp $(OUT)
	$(CXX) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\svc.cpp

$(OUT)\winkey.obj: $(SRC)\winkey.cpp $(SRC)\config.hpp $(SRC)\tinky.hpp $(OUT)
	$(CXX) $(CFLAGS) /Fo"$(OUT)\\" $(SRC)\winkey.cpp

$(OUT)\svc.exe: $(OUT)\svc.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\svc.exe" $** $(LIBS)

$(OUT)\winkey.exe: $(OUT)\winkey.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\winkey.exe" $** $(LIBS)

# ---- tests ----------------------------------------------------------------

$(OUT)\config_test.obj: tests\config_test.cpp $(SRC)\config.hpp $(SRC)\tinky.hpp $(OUT)
	$(CXX) $(CFLAGS) /Fo"$(OUT)\\" tests\config_test.cpp

$(OUT)\config_test.exe: $(OUT)\config_test.obj $(OUT)\config.obj $(OUT)\tinky.obj
	$(LINK) $(LDFLAGS) /OUT:"$(OUT)\config_test.exe" $** $(LIBS)

test: $(OUT)\config_test.exe
	$(OUT)\config_test.exe

clean:
	@if exist "$(OUT)" rmdir /s /q "$(OUT)"

re: clean all
