# Build entry point: the C tree lives in c/.
#
#   nmake            build svc.exe and winkey.exe
#   nmake clean      delete the build output
#
all clean re:
	@cd c && nmake /nologo /f Makefile $@
