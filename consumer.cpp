#include <iostream>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>
#include <semaphore.h>
#include <signal.h>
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

volatile sig_atomic_t running = 1;

void handleSignal(int sig) {
    running = 0;
}

size_t bufferSize(int n) {
    return sizeof(Shared) + (n - 1) * sizeof(Entry);
}

bool waitSem(sem_t *s) {
    while (sem_wait(s) == -1) {
        if (errno == EINTR) {
            if (!running)
                return false;
        }
        else {
            perror("sem_wait");
            exit(1);
        }
    }

    return true;
}

Shared *connectBuffer(int n) {
    int fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);

    if (fd == -1) {
        perror("shm_open");
        exit(1);
    }

    flock(fd, LOCK_EX);

    struct stat st;
    fstat(fd, &st);

    size_t size = bufferSize(n);
    bool first = (st.st_size == 0);

    if (first) {
        if (ftruncate(fd, size) == -1) {
            perror("ftruncate");
            exit(1);
        }
    }
    else if (st.st_size != (off_t)size) {
        std::cout << "Buffer size is different.\n";
        exit(1);
    }

    Shared *data = (Shared *)mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

    if (data == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }

    if (first) {
        data->size = n;
        data->in = 0;
        data->out = 0;
        sem_init(&data->mutex, 1, 1);
        sem_init(&data->empty, 1, n);
        sem_init(&data->full, 1, 0);
        data->magic = MAGIC;
    }
    else if (data->magic != MAGIC || data->size != n) {
        std::cout << "Shared memory error.\n";
        exit(1);
    }

    flock(fd, LOCK_UN);
    close(fd);

    return data;
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        std::cout << "Usage: ./consumer BUFFER_SIZE\n";
        return 1;
    }

    int n = atoi(argv[1]);
    if (n <= 0) {
        std::cout << "Invalid buffer size.\n";
        return 1;
    }

    struct sigaction sa;
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    Shared *data = connectBuffer(n);

    const char *names[11] = {
        "ALUMINIUM", "COTTON", "COPPER", "CRUDEOIL",
        "GOLD", "LEAD", "MENTHAOIL", "NATURALGAS",
        "NICKEL", "SILVER", "ZINC"
    };

    double price[11] = {};
    double history[11][5] = {};
    double avg[11] = {};
    int count[11] = {};
    bool received[11] = {};
    const char *trend[11] = {
        "-", "-", "-", "-", "-", "-", "-", "-", "-", "-", "-" };

    while (running) {
        if (!waitSem(&data->full))
            break;

        if (!waitSem(&data->mutex)) {
            sem_post(&data->full);
            break;
        }

        Entry entry = data->buffer[data->out];
        data->out = (data->out + 1) % n;

        sem_post(&data->mutex);
        sem_post(&data->empty);

        int i = 0;

        while (i < 11 && strcmp(entry.name, names[i]) != 0) {
            i++;
        }

        if (i == 11)
            continue;

        price[i] = entry.price;

        history[i][count[i] % 5] = entry.price;
        count[i]++;

        double sum = 0;
        int num = count[i];

        if (num > 5)
            num = 5;

        int start = (count[i] > 5) ? count[i] % 5 : 0;

        for (int j = 0; j < num; j++) {
            sum += history[i][(start + j) % 5];
        }

        double oldAvg = avg[i];
        avg[i] = sum / num;

        if (received[i]) {
            if (avg[i] > oldAvg)
                trend[i] = "UP ↑";
            else if (avg[i] < oldAvg)
                trend[i] = "DOWN ↓";
            else
                trend[i] = "-";
        }

        received[i] = true;

        std::cout << "\033[2J\033[H";
        std::cout << "         COMMODITY PRICES\n\n";

        std::cout << std::left
                  << std::setw(15) << "COMMODITY"
                  << std::setw(15) << "PRICE"
                  << std::setw(15) << "AVERAGE"
                  << "TREND\n";

        std::cout << "---------------------------------------------\n";

        for (int j = 0; j < 11; j++) {
            std::cout << std::left
                      << std::setw(15) << names[j]
                      << std::fixed << std::setprecision(2)
                      << std::setw(15) << price[j]
                      << std::setw(15) << avg[j];

            if (!received[j])
                std::cout << "-\n";
            else
                std::cout << trend[j] << "\n";
        }
    }
    std::cout << "\nConsumer stopped.\n";
    std::cout << "Cleaning up shared memory...\n";
    sem_destroy(&data->mutex);
    sem_destroy(&data->empty);
    sem_destroy(&data->full);
    munmap(data, bufferSize(n));
    shm_unlink(SHM_NAME);

    return 0;
}
