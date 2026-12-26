# Commodity Prices: Producer-Consumer

A bounded-buffer producer-consumer program in C++ for Linux. Several producer processes generate commodity prices and place them in shared memory. One consumer process reads them and shows a live dashboard. POSIX semaphores keep them synchronized.

Lab 4 for **CC373: Operating Systems**, Computer and Communication Engineering, Faculty of Engineering, Alexandria University.

```text
+--------------+------------+------------+
| Currency     | Price      | AvgPrice   |
+--------------+------------+------------+
| ALUMINIUM    |      0.00  |      0.00  |
| COPPER       |      0.00  |      0.00  |
| COTTON       |      0.00  |      0.00  |
| CRUDEOIL     |  12035.08↑ |  12009.44↑ |
| GOLD         |   1796.16↓ |   1810.22↑ |
| LEAD         |      0.00  |      0.00  |
| MENTHAOIL    |      0.00  |      0.00  |
| NATURALGAS   |      0.00  |      0.00  |
| NICKEL       |      0.00  |      0.00  |
| SILVER       |     24.75↑ |     23.87↑ |
| ZINC         |      0.00  |      0.00  |
+--------------+------------+------------+
```

Green with ↑ means the value went up, red with ↓ means it went down, and cyan means no change. `AvgPrice` is the average of the last 5 prices.

## Build

You need Linux, `g++` and `make`. On Ubuntu:

```bash
sudo apt update
sudo apt install g++ make
```

Then run:

```bash
make
```

## Run

Start the consumer in one terminal:

```bash
./consumer 10
```

Start each producer in its own terminal:

```bash
./producer GOLD 1800 20 500 10
./producer SILVER 23 0.5 300 10
./producer CRUDEOIL 75 2 1000 10
```

The order does not matter: the consumer waits until a producer has created the buffer. Press `Ctrl+C` to stop any of them.

### Arguments

```text
./consumer N
./producer name mean std_dev sleep_interval_ms N
```

| Argument | Meaning |
| --- | --- |
| `name` | One of the commodities in the table above, in capitals |
| `mean`, `std_dev` | Prices are random, drawn from a normal distribution with these values |
| `sleep_interval_ms` | Time between two prices, in milliseconds |
| `N` | Number of buffer slots, from 1 to 1000. Use the same value everywhere |

If the values of `N` differ, the one from the first producer is used and the others print a warning.

## Project structure

| File | Purpose |
| --- | --- |
| `producer.cpp` | Generates prices and places them in the buffer |
| `consumer.cpp` | Takes prices out and draws the dashboard |
| `shared_board.h` | Layout of the shared memory, used by both programs |
| `Makefile` | Builds both programs |

## How it works

The buffer is a circular array of `N` slots in POSIX shared memory (`shm_open` and `mmap`), protected by three semaphores:

| Semaphore | Starts at | Purpose |
| --- | --- | --- |
| `empty` | `N` | Counts free slots. A producer waits when the buffer is full |
| `full` | `0` | Counts filled slots. The consumer waits when the buffer is empty |
| `mutex` | `1` | Lets only one process change the buffer at a time |

| Producer | Consumer |
| --- | --- |
| wait `empty` | wait `full` |
| wait `mutex` | wait `mutex` |
| write to slot `in` | read from slot `out` |
| post `mutex` | post `mutex` |
| post `full` | post `empty` |

Both sides take the counting semaphore **before** the mutex. The other way round, a producer could hold the mutex while waiting for a free slot, and the consumer could never get in to free one.

**Setup:** the first producer creates the shared memory (`O_EXCL` guarantees there is only one creator), initializes it, then sets a `ready` flag that the other processes wait for.

**Cleanup:** the board counts the processes using it, and the last one to exit removes the shared memory. The consumer can be stopped and started again while the producers keep running.

## Limitations

- Only one consumer is supported in practice: a second one would take some of the prices, so each dashboard would be incomplete.
- If a process is killed with `kill -9`, it cannot clean up. Stop the others and run `make clean` before starting again.

## License

Released under the BSD 3-Clause License. See [LICENSE](LICENSE).
