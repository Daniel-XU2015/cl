# Makefile example for mycl -make
CC = mycl.exe
CFLAGS = -O2 -std=c++17

.PHONY: all clean rebuild

all: app.exe

app.exe: main.obj util.obj
	$(CC) $(CFLAGS) main.obj util.obj -o app.exe

main.obj: main.cpp
	$(CC) $(CFLAGS) -c main.cpp -o main.obj

util.obj: util.cpp
	$(CC) $(CFLAGS) -c util.cpp -o util.obj

clean:
	-del main.obj
	-del util.obj
	-del app.exe
