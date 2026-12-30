CC = gcc
CFLAGS=-O2 -Wall
LDLIBS = -lpthread

all: multiclient stockclient stockserver

multiclient: multiclient.c csapp.c csapp.h ../load_client.h
	$(CC) $(CFLAGS) -o $@ multiclient.c csapp.c $(LDLIBS)
stockclient: stockclient.c csapp.c csapp.h
stockserver: stockserver.c echo.c csapp.c csapp.h

clean:
	rm -rf *~ multiclient stockclient stockserver *.o
