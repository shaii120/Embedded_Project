
D := /home/student/rpi-buildroot-2026.08/output/host/bin/
CROSS_COMPILE ?= $(D)aarch64-linux-
CC = $(CROSS_COMPILE)gcc
PKG_CONFIG ?= $(D)pkg-config

TARGET = bin/glasses

SRCDIR = src
INCDIR = include
OBJDIR = build/obj
DEPDIR = build/dep

SOURCES =	main.c \
			app.c \
			sensor.c \
			audio.c \
			warning.c \
			bluetooth.c \
			bluetooth_common.c \
			button.c \
			led.c

OBJECTS = $(addprefix $(OBJDIR)/,$(SOURCES:.c=.o))
DEPENDENCIES = $(addprefix $(DEPDIR)/,$(SOURCES:.c=.d))

GIO_CFLAGS := $(shell $(PKG_CONFIG) --cflags gio-2.0)
GIO_LIBS := $(shell $(PKG_CONFIG) --libs gio-2.0)

override CPPFLAGS += -I$(INCDIR) $(GIO_CFLAGS)
override CFLAGS += -Wall -Wextra -pthread
override LDFLAGS += -pthread
LDLIBS += -li2c -lgpiod -lasound -lm $(GIO_LIBS)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJECTS)
	mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJDIR)/%.o: $(SRCDIR)/%.c
	mkdir -p $(OBJDIR) $(DEPDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP \
		-MF $(DEPDIR)/$*.d -MT $@ -c $< -o $@

-include $(DEPENDENCIES)

clean:
	rm -rf build bin
