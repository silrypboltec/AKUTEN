PREFIX ?= /usr/local
CFLAGS ?= -O2 -g
WARNINGS = -std=c11 -Wall -Wextra -Wshadow -Wno-missing-field-initializers

build/akuten: src/main.c build/libakuten.a
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ src/main.c build/libakuten.a -lm

build/libakuten.a: src/akuten.c src/akuten.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) -fPIC -c -o build/akuten.o src/akuten.c
	$(AR) rcs $@ build/akuten.o

# The extension as one file. Zip has no dates before 1980, and the same one each time gives the same file.
build/akuten.vsix: $(shell find editors/vscode -type f)
	rm -rf build/extension
	mkdir -p build
	cp -r editors/vscode build/extension
	find build/extension -exec touch -t 198001020000 {} +
	cd build && python3 -m zipfile -c akuten.vsix extension/

check: build/akuten
	python3 -B tests/test_akuten.py

.PHONY: check
