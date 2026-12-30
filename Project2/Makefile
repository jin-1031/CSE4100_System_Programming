CC = gcc
CFLAGS = -Og
LDLIBS = -lpthread

PROGS = myshell

all: $(PROGS)

myshell: myshell.c csapp.c
shellex: shellex.c csapp.c

clean:
	rm -f $(PROGS) shellex


.PHONY: test
test: myshell
	python3 -B -m unittest -v test_shell
