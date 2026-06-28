CC      = gcc
CFLAGS  = -Wall -Wextra -pedantic -O2
TARGET  = nimd
TESTER  = test_nimd

all: $(TARGET) $(TESTER)
$(TARGET): nimd.o
	$(CC) $(CFLAGS) -o $(TARGET) nimd.o
nimd.o: nimd.c
	$(CC) $(CFLAGS) -c nimd.c

$(TESTER): test_nimd.o
	$(CC) $(CFLAGS) -o $(TESTER) test_nimd.o

test_nimd.o: test_nimd.c
	$(CC) $(CFLAGS) -c test_nimd.c
clean:
	rm -f *.o $(TARGET) $(TESTER)
.PHONY: all clean
