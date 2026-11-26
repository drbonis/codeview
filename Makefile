CC      ?= cc
CFLAGS  ?= -O2 -g -Wall -Wextra -std=c11
CPPFLAGS += -D_GNU_SOURCE -DNCURSES_WIDECHAR=1
LDLIBS  += -lncursesw
PREFIX  ?= $(HOME)/.local

SRC = $(wildcard src/*.c)
OBJ = $(SRC:.c=.o)

codeview: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)

src/%.o: src/%.c $(wildcard src/*.h)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

install: codeview
	install -D -m 755 codeview $(DESTDIR)$(PREFIX)/bin/codeview

clean:
	rm -f codeview src/*.o

.PHONY: install clean
