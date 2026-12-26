#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <random>
#include <climits>      // INT_MAX
#include <cmath>        // isfinite
#include <unistd.h>
#include <fcntl.h>      // O_CREAT, O_EXCL, O_RDWR
#include <sys/mman.h>   // shm_open, mmap, munmap
#include <sys/stat.h>   // fstat
#include <semaphore.h>
#include <time.h>       // clock_gettime
#include <signal.h>
#include "shared_board.h"
using namespace std;

typedef struct {
    char commodity_name[11];
    double mean;
    double std_dev;
    int sleep_interval;
} Commodity;

static volatile sig_atomic_t keep_running = 1;

static void sig_handler(int _)
{
    (void)_;
    keep_running = 0;
}


// converts text to a number, returns false if it is not entirely a valid number
static bool parse_number(const char *text, double &value)
{
    char *end;
    value = strtod(text, &end);
    return end != text && *end == '\0' && isfinite(value);
}

Commodity* parse_cli(int argc, char* argv[]) {

    if (argc != 6) {
        fprintf(stderr, "Correct format: %s name mean std_dev sleep_interval_ms N\n", argv[0]);
        return nullptr;
    }

    double mean, std_dev, interval;

    if (strlen(argv[1]) > sizeof(Commodity::commodity_name) - 1) {
        fprintf(stderr, "name must be at most %zu characters\n", sizeof(Commodity::commodity_name) - 1);
        return nullptr;
    }
    if (!parse_number(argv[2], mean)) {
        fprintf(stderr, "mean must be a number\n");
        return nullptr;
    }
    if (!parse_number(argv[3], std_dev) || std_dev < 0) {
        fprintf(stderr, "std_dev must be a number that is not negative\n");
        return nullptr;
    }
    // the upper limit keeps sleep_interval * 1000 inside an int
    if (!parse_number(argv[4], interval) || interval < 0 || interval > INT_MAX / 1000) {
        fprintf(stderr, "sleep_interval_ms must be between 0 and %d\n", INT_MAX / 1000);
        return nullptr;
    }

    Commodity *comm = new Commodity();

    strncpy(comm->commodity_name, argv[1], sizeof(comm->commodity_name) - 1);
    comm->commodity_name[sizeof(comm->commodity_name) - 1] = '\0';
    comm->mean = mean;
    comm->std_dev = std_dev;
    comm->sleep_interval = (int)interval;

    return comm;
}

double get_price(double mean, double std_dev) {
    // static: the generator is built once instead of on every call
    static random_device rd;
    static mt19937 generator(rd());
    normal_distribution<double> distribution(mean, std_dev);
    return distribution(generator);
}

string ts() {

    static char buf[40];
    timespec tt;
    struct tm* ti;

    clock_gettime(CLOCK_REALTIME, &tt);
    ti = localtime(&tt.tv_sec);

    size_t n = strftime(buf, sizeof(buf), "[%m/%d/%Y %H:%M:%S", ti);
    snprintf(buf + n, sizeof(buf) - n, ".%03ld]", tt.tv_nsec / 1000000);
    return buf;
}

void prod_memory(Commodity* comm, int size)
{
    // only one process can create the object (O_EXCL); the others attach
    int shm_fd = shm_open(SHM_NAME, O_CREAT | O_EXCL | O_RDWR, 0666);

    bool creator = (shm_fd != -1);

    if (!creator) shm_fd = shm_open(SHM_NAME, O_RDWR, 0666);

    if (shm_fd == -1)
    { 
        perror("shm_open failed"); 
        exit(1); 
    }

    if (creator) 
    {
        if (ftruncate(shm_fd, sizeof(SharedBoard)) == -1)
        { 
            perror("ftruncate failed"); exit(1); 
        }
    } 
    else 
    {
        // wait until the creator has sized the object
        struct stat st;
        do {
            usleep(1000);
            fstat(shm_fd, &st);
        } while (st.st_size < (off_t)sizeof(SharedBoard));
    }

    SharedBoard *board = (SharedBoard*) mmap(nullptr, sizeof(SharedBoard), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (board == MAP_FAILED) { perror("mmap failed"); exit(1); }

    if (creator) {
        sem_init(&board->mutex, 1, 1);
        sem_init(&board->empty, 1, size);
        sem_init(&board->full, 1, 0);
        board->N = size;
        board->in = 0;
        board->out = 0;
        board->attached = 0;
        __sync_synchronize();   // make sure everything above is visible before ready
        board->ready = 1;
    } else {
        while (!board->ready) {
            usleep(1000);
        }
        if (board->N != size)
            fprintf(stderr, "warning: buffer size %d differs from the shared size %d\n", size, board->N);
    }

    close(shm_fd);
    attach_board(board);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sig_handler;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    while (keep_running)
    {
        double price = get_price(comm->mean, comm->std_dev);

        fprintf(stderr, "%s %s: generating a new value %.2f\n", ts().c_str(), comm->commodity_name, price);

        if (sem_wait(&board->empty) == -1) 
            break;                                

        fprintf(stderr, "%s %s: trying to get mutex on shared buffer\n", ts().c_str(), comm->commodity_name);

        if (sem_wait(&board->mutex) == -1){ 
            sem_post(&board->empty); // give the slot back
            break; 
        }   

        // critical section
        BufferSlot *slot = &board->slots[board->in];
        strcpy(slot->commodity_name, comm->commodity_name);
        slot->commodity_price = price;
        board->in = (board->in + 1) % board->N;
        fprintf(stderr, "%s %s: placing %.2f on shared buffer\n", ts().c_str(), slot->commodity_name, slot->commodity_price);
        // end of critical section

        sem_post(&board->mutex);
        sem_post(&board->full);

        fprintf(stderr, "%s %s: sleeping for %d ms\n\n", ts().c_str(), comm->commodity_name, comm->sleep_interval);
        usleep(comm->sleep_interval * 1000);
    }

    detach_board(board);
    delete comm;
}

int main(int argc, char* argv[]) {
    Commodity* comm = parse_cli(argc, argv);
    if (comm == NULL) {
        return 1;
    }
    int size = atoi(argv[5]);
    if (!(size >= 1 && size <= MAX_BUFFER_SLOTS)) {
        fprintf(stderr, "N must be between 1 and %d\n", MAX_BUFFER_SLOTS);
        return 1;
    }
    prod_memory(comm, size);
    return 0;
}