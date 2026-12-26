all: producer consumer

consumer: consumer.cpp shared_board.h
	g++ -Wall consumer.cpp -o consumer -pthread -lrt

producer: producer.cpp shared_board.h
	g++ -Wall producer.cpp -o producer -pthread -lrt

clean:
	rm -f producer consumer /dev/shm/lab_shared_board

.PHONY: clean all 
