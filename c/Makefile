CC      := musl-gcc
CFLAGS  := -std=c11 -Os -static -Wall -Wextra -Werror -Wno-format-truncation -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections
LDFLAGS := -static -Wl,--gc-sections -s
SRCS    := main.c util.c gpu.c sys.c game.c doctor.c daemon.c
OBJS    := $(SRCS:.c=.o)
TARGET  := ../bin/ogrewatch

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p ../bin
	$(CC) $(OBJS) $(LDFLAGS) -o $@

%.o: %.c ogrewatch.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
