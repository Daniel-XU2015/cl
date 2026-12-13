# mycl self-hosting build: compile mycl with itself.
# Usage from the project root:
#   mycl -make -f Makefile.self self
CC = mycl.exe
SRC = src/main.cpp src/tokenizer.cpp src/formatter.cpp src/driver.cpp src/make.cpp src/pe.cpp src/seh.cpp src/dbg.cpp src/fuzz.cpp src/x64.cpp src/pegen.cpp src/native.cpp src/nfront.cpp src/wdk.cpp src/robust.cpp
CFLAGS = -O2 -std=c++17 -DMYCL_SELF_HOST

.PHONY: self clean template all_outputs accept mini native wdkcheck wdm kmdf kmdf_mycl class

self: mycl_boot.exe

mycl_boot.exe: $(SRC)
	$(CC) $(CFLAGS) $(SRC) -o mycl_boot.exe

# cl-style one-command WDM build using the full mycl shim surface.
template:
	$(CC) /nologo /kernel /W4 /WX /GS /EHa /DUNICODE samples/wdm_template.c /link /subsystem:native /entry:DriverEntry /out:wdm_template.sys
	$(CC) -k wdm_template.sys

# Full cl-style C/C++ output matrix: exe, dll, kernel driver.
all_outputs:
	$(CC) /nologo /std:c++17 /EHsc /O2 samples/native_return.c /link /subsystem:console /out:msvc_all.exe
	$(CC) /nologo /std:c++17 /EHsc /LD samples/dll_demo.cpp /Fe:msvc_all.dll
	$(CC) /nologo /kernel /W4 /WX /GS /EHa samples/wdm_dbgbprint.c /link /subsystem:native /entry:DriverEntry /out:msvc_all.sys
	$(CC) -k msvc_all.sys

# Concrete project acceptance: cl-style .exe/.dll/.sys + DbgPrint import.
accept:
	powershell -ExecutionPolicy Bypass -File acceptance\msvc_full\run.ps1

# Pure mycl backend smoke test: no cl.exe / clang / gcc at runtime.
native:
	$(CC) samples/native_return.c -o native_return.exe
	$(CC) -native samples/native_subset.c -o native_subset.exe

# WDK / KMDF / class-extension checks. The .sys targets below go through the
# pure mycl backend; -wdm-check is only an environment preflight.
wdkcheck:
	$(CC) -wdm-check -kmdf -class=netadapter

wdm:
	$(CC) -sys -gs -seh -wdm samples/wdm_minimal.cpp -o wdm_minimal.sys
	$(CC) -k wdm_minimal.sys

kmdf:
	$(CC) -sys -gs -seh -wdm -kmdf=1.33 samples/kmdf_minimal.cpp -o kmdf_minimal.sys
	$(CC) -k kmdf_minimal.sys

kmdf_mycl:
	$(CC) -sys -gs -seh -wdm -kmdf=1.33 samples/kmdf_mycl_minimal.cpp -o kmdf_mycl_minimal.sys
	$(CC) -k kmdf_mycl_minimal.sys

class:
	$(CC) -sys -gs -seh -wdm -kmdf=1.33 -class=netadapter samples/class_minimal.cpp -o class_minimal.sys
	$(CC) -k class_minimal.sys

# Freestanding CRT object used by -crt=mini (built separately: it must not
# carry /GS cookies or any CRT dependency).
mini:
	$(CC) -O0 -std=c++17 -c /GS- /GR- src/mini_crt.cpp -o mini_crt.obj

clean:
	-del mycl_boot.exe
	-del mycl_boot2.exe
	-del mycl_g*.exe
