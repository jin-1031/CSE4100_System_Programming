CC = gcc
CFLAGS = -Og
LDLIBS = -lpthread

PROGS = myshell

all: $(PROGS)

myshell: myshell.c csapp.c
shellex: shellex.c csapp.c

clean:
	rm -f $(PROGS) shellex

