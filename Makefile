all: producer consumer

producer: producer.cpp
	g++ producer.cpp -o producer -pthread

consumer: consumer.cpp
	g++ consumer.cpp -o consumer -pthread

clean:
	rm -f producer consumer
