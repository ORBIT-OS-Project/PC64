OUTPUT ?= initrd.tar.gz
TAR := $(patsubst %.gz,%,$(OUTPUT))
FILES := helloworld.txt

.PHONY: all clean

all: $(OUTPUT)

$(TAR): $(FILES) Makefile
	mkdir -p $(@D)
	tar --format=ustar -cf $@ $(FILES)

$(OUTPUT): $(TAR)
	gzip -n -c $< > $@

clean:
	rm -f $(TAR) $(OUTPUT)
