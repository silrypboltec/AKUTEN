PREFIX ?= /usr/local
CFLAGS ?= -O2 -g
WARNINGS = -std=c11 -Wall -Wextra -Wshadow -Wno-missing-field-initializers

build/akuten: src/main.c build/libakuten.a
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ src/main.c build/libakuten.a -lm

build/libakuten.a: src/akuten.c src/akuten.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -fPIC -c -o build/akuten.o src/akuten.c
	$(AR) rcs $@ build/akuten.o

check: build/akuten
	python3 -B tests/test_akuten.py

.PHONY: check
