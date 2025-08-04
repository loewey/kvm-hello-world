#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <string.h>
#include <stdint.h>
#include <linux/kvm.h>

// IO Techniques

// #define USE_BASELINE
// #define USE_MMIO
// #define USE_POLLER
#define USE_EVENTFD

#define MEM_SIZE 2*1024*1024
#define MMIO_ADDRESS 0x200000
#define MMIO_SIZE 8

#define CR0_PE 1u
#define CR0_MP (1U << 1)
#define CR0_ET (1U << 4)
#define CR0_NE (1U << 5)
#define CR0_WP (1U << 16)
#define CR0_AM (1U << 18)
#define CR0_PG (1U << 31)

#define CR4_PAE (1U << 5)

#define EFER_LME (1U << 8)
#define EFER_LMA (1U << 10)

#define PDE64_PRESENT 1
#define PDE64_RW (1U << 1)
#define PDE64_USER (1U << 2)
#define PDE64_PS (1U << 7)

struct vm {
	int sys_fd;
	int fd;
	char *mem;
#ifdef USE_EVENTFD
	int eventfd;
	int epoll_fd;
#endif
#ifdef USE_POLLER
	pid_t poller_pid;
	uint64_t *poll_address;
#endif
#ifdef USE_MMIO
	uint64_t mmio_data;
#endif
};

void vm_init(struct vm *vm, size_t mem_size)
{
	int api_ver;

	vm->sys_fd = open("/dev/kvm", O_RDWR);
	if (vm->sys_fd < 0)
    {
		perror("open /dev/kvm");
		exit(1);
	}

	api_ver = ioctl(vm->sys_fd, KVM_GET_API_VERSION, 0);
	if (api_ver < 0)
    {
		perror("KVM_GET_API_VERSION");
		exit(1);
	}

	if (api_ver != KVM_API_VERSION)
    {
		fprintf(stderr, "Got KVM api version %d, expected %d\n",
			api_ver, KVM_API_VERSION);
		exit(1);
	}

	vm->fd = ioctl(vm->sys_fd, KVM_CREATE_VM, 0);
	if (vm->fd < 0)
    {
		perror("KVM_CREATE_VM");
		exit(1);
	}

	vm->mem = mmap(NULL, mem_size, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (vm->mem == MAP_FAILED)
    {
		perror("mmap mem");
		exit(1);
	}

#ifdef USE_MMIO
	struct kvm_userspace_memory_region memreg = {
		.slot = 0,
		.flags = 0,
		.guest_phys_addr = 0,
		.memory_size = MMIO_ADDRESS,  // up to 0x200000 EXCLUSIVE 
		.userspace_addr = (unsigned long)(vm->mem)
	};


	if (ioctl(vm->fd, KVM_SET_USER_MEMORY_REGION, &memreg) < 0)
	{
		perror("KVM_SET_USER_MEMORY_REGION");
		exit(1);
	}

	printf("Set up MMIO region at 0x%lx (unmapped - will cause VM exits)\n", MMIO_ADDRESS);
#else
    struct kvm_userspace_memory_region memreg = {
        memreg.slot = 0,
        memreg.flags = 0,
        memreg.guest_phys_addr = 0,
        memreg.memory_size = mem_size,
        memreg.userspace_addr = (unsigned long)(vm->mem)
    };

    if (ioctl(vm->fd, KVM_SET_USER_MEMORY_REGION, &memreg) < 0)
    {
        perror("KVM_SET_USER_MEMORY_REGION");
        exit(1);
    }
#endif
    const char* binary_filename;
#ifdef USE_BASELINE
    binary_filename = "rdtsc_baseline.bin";
#else
    binary_filename = "rdtsc_unified.bin";
#endif

    FILE* hexdump_file = fopen(binary_filename,"r");
    if (!hexdump_file)
    {
        perror("fopen binary file");
        exit(1);
    }

    fseek(hexdump_file,0,SEEK_END);
    long file_size = ftell(hexdump_file);
    printf("Loaded binary file size: %ld bytes\n", file_size);

    fseek(hexdump_file,0,SEEK_SET);

    if (fread(vm->mem, 1, file_size, hexdump_file) != file_size)
    {
        perror("fread");
        exit(1);
    }
    fclose(hexdump_file);
    printf("Binary loaded into VM memory successfully\n");

#ifdef USE_EVENTFD
	vm->eventfd = eventfd(0, EFD_NONBLOCK);
	if (vm->eventfd < 0)
    {
		perror("eventfd");
		exit(1);
	}

	vm->epoll_fd = epoll_create1(0);
	if (vm->epoll_fd < 0)
    {
		perror("epoll_create1");
		exit(1);
	}

	struct epoll_event ev;
	ev.events = EPOLLIN;
	ev.data.ptr = vm;
	if (epoll_ctl(vm->epoll_fd, EPOLL_CTL_ADD, vm->eventfd, &ev) < 0)
    {
		perror("epoll_ctl");
		exit(1);
	}

    // The IOEVENTFD region (just 0x200000)
	struct kvm_ioeventfd ioeventfd =
    {
		.datamatch = 0,
		.addr = MMIO_ADDRESS,
		.len = MMIO_SIZE,
		.fd = vm->eventfd,
		.flags = KVM_IOEVENTFD_FLAG_DATAMATCH,
		.datamatch = 0x12345678,
	};

	if (ioctl(vm->fd, KVM_IOEVENTFD, &ioeventfd) < 0)
    {
		perror("KVM_IOEVENTFD");
		exit(1);
	}

	printf("Set up KVM_IOEVENTFD for MMIO address 0x%lx\n", MMIO_ADDRESS);
#endif

#ifdef USE_POLLER
	vm->poll_address = (uint64_t*)(vm->mem + MMIO_ADDRESS);
	printf("Set up polling address at 0x%lx\n", MMIO_ADDRESS);
#endif
}

struct vcpu
{
	int fd;
	struct kvm_run *kvm_run;
};

void vcpu_init(struct vm *vm, struct vcpu *vcpu)
{
	int vcpu_mmap_size;

	vcpu->fd = ioctl(vm->fd, KVM_CREATE_VCPU, 0);
        if (vcpu->fd < 0)
        {
		perror("KVM_CREATE_VCPU");
                exit(1);
		}
	vcpu_mmap_size = ioctl(vm->sys_fd, KVM_GET_VCPU_MMAP_SIZE, 0);
        if (vcpu_mmap_size <= 0)
        {
		perror("KVM_GET_VCPU_MMAP_SIZE");
                exit(1);
		}

	vcpu->kvm_run = mmap(NULL, vcpu_mmap_size, PROT_READ | PROT_WRITE,
			     MAP_SHARED, vcpu->fd, 0);
	if (vcpu->kvm_run == MAP_FAILED)
    {
		perror("mmap kvm_run");
		exit(1);
	}
}

#ifdef USE_POLLER
void poller_process(struct vm *vm)
{
	printf("Poller process started, monitoring address 0x%lx\n", MMIO_ADDRESS);
	printf("Initial value at address: 0x%lx\n", *vm->poll_address);

	int events_detected = 0;
	uint64_t last_value = 0;
	int poll_count = 0;

	while (1)
    {
		uint64_t current_value = *vm->poll_address;
		poll_count++;

		if (current_value != last_value)
        {
			printf("Poller: value changed from 0x%lx to 0x%lx (count: %d)\n",
			       last_value, current_value, poll_count);

			if (current_value == 0x12345678)
            {
				events_detected++;
				printf("Poller: detected event #%d\n", events_detected);
			}
			last_value = current_value;
		}

		if (events_detected >= 1000)
        {
			break;
		}

		if (poll_count > 10000000)
        {
			printf("Poller: safety timeout reached after %d polls\n", poll_count);
			break;
		}
	}

	printf("Poller detected %d events in %d polls\n", events_detected, poll_count);
	exit(0);
}
#endif

int run_vm(struct vm *vm, struct vcpu *vcpu)
{
	uint64_t starting_address = (vm->mem+0x10000);
	uint64_t ending_address = (vm->mem+0x10000 + 1000*16);

#ifdef USE_POLLER
	vm->poller_pid = fork();
	if (vm->poller_pid == 0)
    {
		poller_process(vm);
	} else if (vm->poller_pid < 0)
    {
		perror("fork");
		exit(1);
	}
#endif

#ifdef USE_EVENTFD
	int mmio_events = 0;
	struct epoll_event events[10];
	int timeout_ms = 1000; // Considering it's an extra 1 second of latency?? 
#endif

	for (;;) {
#ifdef USE_EVENTFD
		int nfds = epoll_wait(vm->epoll_fd, events, 10, timeout_ms);

		if (nfds < 0) {
			if (errno == EINTR)
            {
				continue;
			}
			perror("epoll_wait");
			exit(1);
		}

		for (int i = 0; i < nfds; i++)
        {
			if (events[i].data.ptr == vm)
            {
				uint64_t value;
				if (read(vm->eventfd, &value, sizeof(value)) == sizeof(value))
                {
					mmio_events++;
				}
			}
		}
#endif

		if (ioctl(vcpu->fd, KVM_RUN, 0) < 0) {
			if (errno == EINTR) {continue;}
			perror("KVM_RUN");
			exit(1);
		}

		printf("VM exited with reason: %d (KVM_EXIT_MMIO=%d, KVM_EXIT_HLT=%d)\n", 
		       vcpu->kvm_run->exit_reason, KVM_EXIT_MMIO, KVM_EXIT_HLT);

        if(vcpu->kvm_run->exit_reason == KVM_EXIT_HLT)
        {
			printf("VM halted successfully - processing data...\n");
#ifdef USE_EVENTFD
			printf("Total MMIO events handled: %d\n", mmio_events);
#endif
			break;
        }
#ifdef USE_MMIO
        else if(vcpu->kvm_run->exit_reason == KVM_EXIT_MMIO)
        {
            if (vcpu->kvm_run->mmio.phys_addr == MMIO_ADDRESS) {
                printf("MMIO EXIT HAS OCCURED at expected address 0x%lx\n", MMIO_ADDRESS);
            } else {
                printf("MMIO exit at unexpected address 0x%llx (expected 0x%lx)\n",
                       vcpu->kvm_run->mmio.phys_addr, MMIO_ADDRESS);
            }
            continue;  
        }
#endif
        else if(vcpu->kvm_run->exit_reason == KVM_EXIT_SHUTDOWN)
        {
			printf("VM shutdown (probably a triple fault again)\n");
			exit(1);
        }
        else
        {
			printf("exit reason: %d\n", vcpu->kvm_run->exit_reason);
			exit(1);
        }
	}

#ifdef USE_POLLER
	waitpid(vm->poller_pid, NULL, 0);
#endif
	const char* csv_filename;
#ifdef USE_BASELINE
	csv_filename = "benchmark_baseline.csv";
#elif defined(USE_MMIO)
	csv_filename = "benchmark_mmio.csv";
#elif defined(USE_POLLER)
	csv_filename = "benchmark_poller.csv";
#elif defined(USE_EVENTFD)
	csv_filename = "benchmark_eventfd.csv";
#endif

	FILE* csv_benchmark = fopen(csv_filename, "w+");
	fprintf(csv_benchmark, "seq_number,initial_rdtsc,final_rdtsc,latency_cycles\n");

	for(uint64_t curr_address = starting_address; curr_address < ending_address; curr_address += 0x10)
	{
		static int x = 1;
		uint64_t* initial_rdtsc = (uint64_t*)(curr_address);
		uint64_t* final_rdtsc = (uint64_t*)(curr_address + 0x08);
		uint64_t latency = (*final_rdtsc) - (*initial_rdtsc);

		printf("initial rdtsc: %lu, final rdtsc: %lu, latency: %lu cycles #%d\n",
		       *initial_rdtsc, *final_rdtsc, latency, x);
		fprintf(csv_benchmark, "%d,%lu,%lu,%lu\n", x, *initial_rdtsc, *final_rdtsc, latency);
		x++;
	}

#ifdef USE_BASELINE
	printf("\nBaseline results saved to %s\n", csv_filename);
#elif defined(USE_MMIO)
	printf("\nMMIO results saved to %s\n", csv_filename);
#elif defined(USE_POLLER)
	printf("\nPoller results saved to %s\n", csv_filename);
#elif defined(USE_EVENTFD)
	printf("\nEventFD results saved to %s\n", csv_filename);
#endif

    fclose(csv_benchmark);
    exit(0);
}

static void setup_64bit_code_segment(struct kvm_sregs *sregs)
{
	struct kvm_segment seg = {
		.base = 0,
		.limit = 0xffffffff,
		.selector = 1 << 3,
		.present = 1,
		.type = 11, /* Code: execute, read, accessed */
		.dpl = 0,
		.db = 0,
		.s = 1, /* Code/data */
		.l = 1,
		.g = 1, /* 4KB granularity */
	};

	sregs->cs = seg;

	seg.type = 3; /* Data: read/write, accessed */
	seg.selector = 2 << 3;
	sregs->ds = sregs->es = sregs->fs = sregs->gs = sregs->ss = seg;
}

static void setup_long_mode(struct vm *vm, struct kvm_sregs *sregs)
{
	uint64_t pml4_addr = 0x1000;
	uint64_t *pml4 = (void *)(vm->mem + pml4_addr);

	uint64_t pd_addr = 0x2000;
	uint64_t *pd = (void *)(vm->mem + pd_addr);

	pml4[0] = PDE64_PRESENT | PDE64_RW | PDE64_USER | pd_addr;
	pd[0] = PDE64_PRESENT | PDE64_RW | PDE64_USER | PDE64_PS;

	sregs->cr3 = pml4_addr;
	sregs->cr4 = CR4_PAE;
	sregs->cr0
		= CR0_PE | CR0_MP | CR0_ET | CR0_NE | CR0_WP | CR0_AM | CR0_PG;
	sregs->efer = EFER_LME | EFER_LMA;

	setup_64bit_code_segment(sregs);
}

int run_long_mode(struct vm *vm, struct vcpu *vcpu)
{
	struct kvm_sregs sregs;
	struct kvm_regs regs;

        if (ioctl(vcpu->fd, KVM_GET_SREGS, &sregs) < 0) {
		perror("KVM_GET_SREGS");
		exit(1);
	}

	setup_long_mode(vm, &sregs);

        if (ioctl(vcpu->fd, KVM_SET_SREGS, &sregs) < 0) {
		perror("KVM_SET_SREGS");
		exit(1);
	}

	memset(&regs, 0, sizeof(regs));
	regs.rflags = 2;
	regs.rip = 0;
	regs.rsp =0x1FF000;

	if (ioctl(vcpu->fd, KVM_SET_REGS, &regs) < 0) {
		perror("KVM_SET_REGS");
		exit(1);
	}

	return run_vm(vm, vcpu);
}

int main()
{
	struct vm vm;
	struct vcpu vcpu;

    vm_init(&vm,MEM_SIZE);
    vcpu_init(&vm,&vcpu);
    return !run_long_mode(&vm, &vcpu);
	return 1;
}