
D := /home/student/rpi-buildroot-2026.08/output/host/bin/
CROSS_COMPILE := $(D)aarch64-linux-
CC = $(CROSS_COMPILE)gcc

TARGET = bin/glasses

SRCDIR = src
INCDIR = include
OBJDIR = build/obj
DEPDIR = build/dep

SOURCES =	main.c \
			app.c \
			sensor.c \
			audio.c \
			warning.c

OBJECTS = $(addprefix $(OBJDIR)/,$(SOURCES:.c=.o))
DEPENDENCIES = $(addprefix $(DEPDIR)/,$(SOURCES:.c=.d))

CPPFLAGS += -I$(INCDIR)
CFLAGS += -Wall -Wextra -pthread
LDFLAGS += -pthread
LDLIBS += -li2c -lgpiod -lasound -lm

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
