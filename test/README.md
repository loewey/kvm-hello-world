# Doorbell cost analysis 

This is a project with the goal of analyzing the different 'costs' of handling IO operations such as handling in userspace, direct Polling and 
IOEVENTFDs to measure the benefits and downsides in varying scenarios

## Structure 

- *** C code Hypervisor *** (`KVM_lab2_unified.c`) : Produces and manages the Guest VM 
- *** as Guest Executable *** (`rdtsc_unified.as/rdtsc_baseline.as`): The guest performs an IO operation in the form of write to memory 
- *** py Graphing script *** (`graphing_script.py`) : NOT DONE YET


### Prerequisites

- Linux Operating System 
- GCC Compiler 
- Root privileges (needed for KVM)
 
