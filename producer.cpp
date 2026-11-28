#include <iostream>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <chrono>
#include <thread>
#include <ctime>
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>
#include <semaphore.h>
#define SHM_NAME "/commodity_buffer"
#define MAGIC 12345

struct Entry {
    char name[11];
    double price;
};

struct Shared {
    int magic;
    int size;
    int in;
    int out;
    sem_t mutex;
    sem_t empty;
    sem_t full;
    Entry buffer[1];
};

size_t getSize(int n) {
    return sizeof(Shared) + (n - 1) * sizeof(Entry);
}

void waitSem(sem_t *sem) {
    while (sem_wait(sem) == -1) {
        if (errno != EINTR) {
            perror("sem_wait");
            exit(1);
        }
    }
}

void log(const char *name, const char *message) {
    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    tm t;
    localtime_r(&now.tv_sec, &t);
    char timeText[40];
    strftime(timeText, sizeof(timeText),
             "%m/%d/%Y %H:%M:%S", &t);

    fprintf(stderr, "[%s.%03ld] %s: %s\n",
            timeText, now.tv_nsec / 1000000,
            name, message);
}

Shared *connectShared(int n) {
    int fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);

    if (fd == -1) {
        perror("shm_open");
        exit(1);
    }

    flock(fd, LOCK_EX);
    struct stat info;
    fstat(fd, &info);
    size_t size = getSize(n);
    bool first = (info.st_size == 0);

    if (first) {
        if (ftruncate(fd, size) == -1) {
            perror("ftruncate");
            exit(1);
        }
    }
    else if (info.st_size != (off_t)size) {
        std::cerr << "Error: Buffer size does not match.\n";
        exit(1);
    }

    Shared *shared = (Shared *)mmap(
        nullptr, size,
        PROT_READ | PROT_WRITE,
        MAP_SHARED, fd, 0
    );

    if (shared == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }

    if (first) {
        shared->size = n;
        shared->in = 0;
        shared->out = 0;

        if (sem_init(&shared->mutex, 1, 1) == -1 ||
            sem_init(&shared->empty, 1, n) == -1 ||
            sem_init(&shared->full, 1, 0) == -1) {
            perror("sem_init");
            exit(1);
        }

        shared->magic = MAGIC;
    }
    else if (shared->magic != MAGIC || shared->size != n) {
        std::cerr << "Error: Shared memory is not initialized correctly.\n";
        exit(1);
    }

    flock(fd, LOCK_UN);
    close(fd);

    return shared;
}

bool validName(const char *name) {
    const char *commodities[] = {
        "ALUMINIUM",
        "COTTON",
        "COPPER",
        "CRUDEOIL",
        "GOLD",
        "LEAD",
        "MENTHAOIL",
        "NATURALGAS",
        "NICKEL",
        "SILVER",
        "ZINC"
    };

    for (int i = 0; i < 11; i++) {
        if (strcmp(name, commodities[i]) == 0) {
            return true;
        }
    }

    return false;
}

int main(int argc, char *argv[]) {

    if (argc != 6) {
        std::cerr << "Usage: ./producer NAME MEAN STDDEV TIME SIZE\n";
        return 1;
    }

    char name[11];

    if (strlen(argv[1]) == 0 || strlen(argv[1]) > 10) {
        std::cerr << "Name must contain 1 to 10 characters.\n";
        return 1;
    }

    if (!validName(argv[1])) {
        std::cerr << "Invalid commodity name.\n";
        return 1;
    }

    strcpy(name, argv[1]);

    char *end;

    double mean = strtod(argv[2], &end);
    if (*end != '\0') {
        std::cerr << "Mean must be a number.\n";
        return 1;
    }

    double stddev = strtod(argv[3], &end);
    if (*end != '\0') {
        std::cerr << "StdDev must be a number.\n";
        return 1;
    }

    int interval = atoi(argv[4]);
    int n = atoi(argv[5]);

    if (stddev < 0 || interval <= 0 || n <= 0) {
        std::cerr << "Invalid arguments.\n";
        return 1;
    }

    Shared *shared = connectShared(n);

    std::random_device rd;
    std::mt19937 gen(rd());
    std::normal_distribution<double> dist(mean, stddev);

    while (true) {

        double price = dist(gen);

        char message[100];

        snprintf(message, sizeof(message),
                 "generating a new value %.2f", price);
        log(name, message);

        log(name, "trying to get mutex on shared buffer");

        waitSem(&shared->empty);
        waitSem(&shared->mutex);

        strcpy(shared->buffer[shared->in].name, name);
        shared->buffer[shared->in].price = price;

        shared->in = (shared->in + 1) % n;

        snprintf(message, sizeof(message),
                 "placing %.2f on shared buffer", price);
        log(name, message);

        sem_post(&shared->mutex);
        sem_post(&shared->full);

        snprintf(message, sizeof(message),
                 "sleeping for %d ms", interval);
        log(name, message);

        std::this_thread::sleep_for(
            std::chrono::milliseconds(interval)
        );
    }

    return 0;
}
