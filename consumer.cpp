#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>      // O_RDWR
#include <sys/mman.h>   // shm_open, mmap, munmap, shm_unlink
#include <sys/stat.h>   // fstat
#include <semaphore.h>
#include <signal.h>
#include <deque>
#include <string>
#include "shared_board.h"
#define COLOR_RED   "\033[31m"
#define COLOR_GREEN "\033[32m"
#define COLOR_CYAN  "\033[36m"
#define COLOR_RESET "\033[0m"
#define NUM_COMMODITIES 11
using namespace std;

enum Direction { FLAT, UP, DOWN };

typedef struct{
    char table_comm_name [11];
    deque<double> prices; // deque = double-ended queue 
    double current_price;
    double current_average;
    double previous_price;
    double previous_average;
} ConsumerRow;

static volatile sig_atomic_t keep_running = 1;

static void sig_handler(int sig)
{
    (void)sig;
    keep_running = 0;
}

static Direction get_direction(double cur, double prev, bool has_prev)
{
    if (!has_prev || cur == prev) return FLAT;
    return cur > prev ? UP : DOWN;
}

// Builds one cell such as "199.00↓" (colored), returned as a string.
static string make_cell(double value, Direction dir)
{
    static const char* const COLORS[] = { COLOR_CYAN, COLOR_GREEN, COLOR_RED };
    static const char* const ARROWS[] = { " ", "↑", "↓" };

    char num[32];
    snprintf(num, sizeof(num), "%9.2lf", value);
    return string(COLORS[dir]) + num + ARROWS[dir] + COLOR_RESET;
}

void draw_dashboard(const ConsumerRow table[])
{
    const string border = "+" + string(14, '-') + "+" + string(12, '-') + "+" + string(12, '-') + "+\n";

    // build the whole frame in memory first
    string frame = "\033[H\033[2J"; // clear screen and cursor to top
    frame += border;
    frame += "| Currency     | Price      | AvgPrice   |\n";
    frame += border;

    for (int i = 0; i < NUM_COMMODITIES; i++) {
        const ConsumerRow& r = table[i];
        bool has_prev = r.prices.size() > 1;

        char name[16];
        snprintf(name, sizeof(name), "%-12s", r.table_comm_name);

        frame += "| " + string(name) + " | "
              + make_cell(r.current_price,   get_direction(r.current_price,   r.previous_price,   has_prev)) + " | "
              + make_cell(r.current_average, get_direction(r.current_average, r.previous_average, has_prev)) + " |\n";
    }
    frame += border;

    // one write per redraw
    fwrite(frame.data(), 1, frame.size(), stdout);
    fflush(stdout);
}

void init_consumer_shared_memory(int size)
{

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sig_handler;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    // wait for a producer to create the object
    int shm_fd = -1;
    while (keep_running && (shm_fd = shm_open(SHM_NAME, O_RDWR, 0666)) == -1)
        usleep(100000);
    if (!keep_running) 
        return;

    // wait until the producer has sized it
    struct stat st;
    do {
        usleep(1000);
        fstat(shm_fd, &st);
    } while (keep_running && st.st_size < (off_t)sizeof(SharedBoard));
    if (!keep_running) { close(shm_fd); return; }

    SharedBoard *board = (SharedBoard*) mmap(nullptr, sizeof(SharedBoard), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (board == MAP_FAILED) { 
        perror("mmap failed"); 
        exit(1); 
    }

    close(shm_fd);

    // wait until the producer has initialized the semaphores
    while (keep_running && !board->ready)
        usleep(1000);

    if (!keep_running){ 
        munmap(board, sizeof(SharedBoard)); 
        return; 
    }

    attach_board(board);

    if (board->N != size)
        fprintf(stderr, "warning: buffer size %d differs from the producers' size %d\n", size, board->N);


    const char* alphabetical_table_names[11] = {"ALUMINIUM", "COPPER", 
        "COTTON", "CRUDEOIL",
        "GOLD", "LEAD","MENTHAOIL", 
        "NATURALGAS", "NICKEL", "SILVER", "ZINC"};

    ConsumerRow table[11];

    for (int i=0;i<11;i++) {
        strcpy(table[i].table_comm_name, alphabetical_table_names[i]);
        table[i].current_price = 0.0;
        table[i].current_average = 0.0;
        table[i].previous_average = 0.0;
        table[i].previous_price = 0.0;
    }

    draw_dashboard(table);   // initial table

    while (keep_running)
    {
        ConsumerRow* wanted_row = nullptr;

        if (sem_wait(&board->full) == -1)
            break;

        if (sem_wait(&board->mutex) == -1) {
            sem_post(&board->full);     // give the count back
            break;
        }

        // critical section
        char name[11];
        char* indexed_name = board->slots[board->out].commodity_name;
        double indexed_price = board->slots[board->out].commodity_price;
        strcpy(name, indexed_name);
        double price = indexed_price;
        board->out = (board->out + 1) % board->N;

        // end of critical section

        sem_post(&board->mutex);
        sem_post(&board->empty);

        for(auto& row : table) {   
            if (strcmp(name,row.table_comm_name)==0){
                wanted_row = &row;
                break;
            }
        }

        if (wanted_row == nullptr){
            fprintf(stderr,"Commodity name entered (%s) not in table\n",name);
            continue;
        }

        // previous = present (price & average)
        // current price = price (calculated above)
        // current average = sum of deque / 
        wanted_row->previous_price = wanted_row->current_price;
        wanted_row->previous_average = wanted_row->current_average;

        if (wanted_row->prices.size() == 5)
        {
            wanted_row->prices.pop_front();
        }
        wanted_row->prices.push_back(price);

        wanted_row->current_price = price;

        double sum = 0.0;
        for (double a : wanted_row->prices){
            sum += a;
        }
        wanted_row->current_average = sum/(wanted_row->prices.size());


        draw_dashboard(table); 
    }

    detach_board(board);
    printf("\n");
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Correct format: %s N\n", argv[0]);
        return 1;
    }
    int size = -1;
    size = atoi(argv[1]);
    if (size < 1 || size > MAX_BUFFER_SLOTS) {
        fprintf(stderr, "N must be between 1 and %d\n", MAX_BUFFER_SLOTS);
        return 1;
    }
    init_consumer_shared_memory(size);
    return 0;
}