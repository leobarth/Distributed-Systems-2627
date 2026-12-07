#include <mpi.h>
#include <stdio.h>
#include <unistd.h>

#define HOST_MAX 256

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);

    int world_size, world_rank;
    MPI_Comm_size(MPI_COMM_WORLD, &world_size);
    MPI_Comm_rank(MPI_COMM_WORLD, &world_rank);

    char hostname[HOST_MAX];
    hostname[0] = '\0';
    gethostname(hostname, sizeof(hostname));
    hostname[HOST_MAX - 1] = '\0';

    if (world_rank == 0) {
        printf("Rank 0 is running on: %s\n", hostname);
        for (int src = 1; src < world_size; src++) {
            char buf[HOST_MAX];
            MPI_Recv(buf, HOST_MAX, MPI_CHAR, src, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            printf("Rank %d is running on: %s\n", src, buf);
        }
    } else {
        MPI_Send(hostname, HOST_MAX, MPI_CHAR, 0, 0, MPI_COMM_WORLD);
    }

    MPI_Finalize();
    return 0;
}
