CC      = gcc
CFLAGS  = -Wall -Wextra -pedantic -g -D_POSIX_C_SOURCE=200809L

SRCS    = mysh_core.c mysh_pipeline.c   # add your partner's file here
OBJS    = $(SRCS:.c=.o)
TARGET  = mysh

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c mysh.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)