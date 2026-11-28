# Makefile — Slidescript compiler, built from a single unified source.
CC := $(shell command -v tcc >/dev/null 2>&1 && echo tcc || echo gcc)
# gnu11 so POSIX stdio (used by inlined miniz) is declared.
CFLAGS := -std=gnu11 -O2 -Wall -Wextra

all: present

present: slidescript.o
	$(CC) $(CFLAGS) -o $@ $^

slidescript.o: slidescript.c pptx_gen.h
	$(CC) $(CFLAGS) -c $< -o $@

ppt-demo: present
	./present demo.pres output.pptx

clean:
	rm -f *.o present output.pptx

.PHONY: all clean ppt-demo
