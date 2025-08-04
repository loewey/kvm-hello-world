
# Configuration - uncomment ONE of these to select the method
# BASELINE=1
# MMIO=1
# POLLER=1
EVENTFD=1

all: assemble binary compile

clean:
	rm -f KVM_lab2_baseline KVM_lab2_mmio KVM_lab2_poller KVM_lab2_eventfd rdtsc_unified rdtsc_unified.elf rdtsc_unified.bin rdtsc_baseline rdtsc_baseline.bin rdtsc_unified rdtsc_baseline

assemble:
	as -o rdtsc_unified rdtsc_unified.as
	as -o rdtsc_baseline rdtsc_baseline.as

binary:
	objcopy -j .text -O binary rdtsc_unified rdtsc_unified.bin
	objcopy -j .text -O binary rdtsc_baseline rdtsc_baseline.bin

compile:


ifdef BASELINE
	gcc -o KVM_lab2_baseline KVM_lab2_unified.c -DUSE_BASELINE 

endif
ifdef MMIO
	gcc -o KVM_lab2_mmio KVM_lab2_unified.c -DUSE_MMIO 

endif
ifdef POLLER
	gcc -o KVM_lab2_poller KVM_lab2_unified.c -DUSE_POLLER 

endif
ifdef EVENTFD
	gcc -o KVM_lab2_eventfd KVM_lab2_unified.c -DUSE_EVENTFD

endif

run_baseline: compile
	sudo ./KVM_lab2_baseline

run_mmio: compile
	sudo ./KVM_lab2_mmio

run_poller: compile
	sudo ./KVM_lab2_poller

run_eventfd: compile
	sudo ./KVM_lab2_eventfd


help:
	@echo "  make BASELINE=1         - Build baseline"
	@echo "  make MMIO=1            - Build MMIO"
	@echo "  make POLLER=1          - Build poller"
	@echo "  make EVENTFD=1         - Build EventFD"
	@echo "  make run_baseline       - Build and run baseline"
	@echo "  make run_mmio          - Build and run MMIO"
	@echo "  make run_poller        - Build and run poller"
	@echo "  make run_eventfd       - Build and run EventFD"
	@echo "  make clean             - Clean build files" 