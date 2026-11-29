# Makefile — pptx Slidescript compiler + the unified `office` front-end that
# also builds the sibling docxgen/xlsxgen generators.
CC := $(shell command -v tcc >/dev/null 2>&1 && echo tcc || echo gcc)
# gnu11 so the inlined file (POSIX stdio) and shared core build cleanly.
CFLAGS := -std=gnu11 -O2 -Wall -Wextra
CORE := tools/core_zip.c tools/core_build.c

all: present docxgen xlsxgen office

present: slidescript.c
	$(CC) $(CFLAGS) -o $@ slidescript.c

docxgen: ../docxgen/docxgen.c $(CORE)
	$(CC) $(CFLAGS) -o $@ ../docxgen/docxgen.c $(CORE)

xlsxgen: ../xlsxgen/xlsxgen.c $(CORE)
	$(CC) $(CFLAGS) -o $@ ../xlsxgen/xlsxgen.c $(CORE)

office: tools/office.c
	$(CC) $(CFLAGS) -o $@ tools/office.c

ppt-demo: present
	./present demo.pres output.pptx

clean:
	rm -f *.o present docxgen xlsxgen office output.pptx

.PHONY: all clean ppt-demo
