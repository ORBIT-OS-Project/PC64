OUTPUT ?= initrd.tar.gz
TAR := $(patsubst %.gz,%,$(OUTPUT))
PROGRAMS := $(addprefix $(dir $(OUTPUT)),counter.orb about.orb)
OASM_SOURCE ?= ../libs/OASM
OASM_BUILD := $(abspath $(dir $(OUTPUT))oasm)
SYSTEM_DIR ?= $(abspath ../libs/SYSTEM)
OASM ?= $(OASM_BUILD)/bin/oasm
OASM_DEP := $(filter $(OASM_BUILD)/bin/oasm,$(OASM))

.PHONY: all clean FORCE

all: $(OUTPUT)

$(OASM_BUILD)/bin/oasm: FORCE
	$(MAKE) -C "$(OASM_SOURCE)" BUILD_DIR="$(OASM_BUILD)" SYSTEM_DIR="$(abspath $(SYSTEM_DIR))"

$(PROGRAMS): $(dir $(OUTPUT))%.orb: %.oasm $(OASM_DEP)
	mkdir -p $(@D)
	$(OASM) -o $@ $<

$(TAR): helloworld.txt $(PROGRAMS) Makefile
	mkdir -p $(@D)
	tar --format=ustar -cf $@ helloworld.txt -C $(dir $(OUTPUT)) $(notdir $(PROGRAMS))

$(OUTPUT): $(TAR)
	gzip -n -c $< > $@

clean:
	rm -f $(TAR) $(OUTPUT) $(PROGRAMS)
