#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>

#define M 40
#define N 20

int main(int argc, char **argv) {
	MPI_Init(&argc, &argv);

	int rank, size;
	MPI_Comm_rank(MPI_COMM_WORLD, &rank);
	MPI_Comm_size(MPI_COMM_WORLD, &size);

	int base = M / size;
	int rem = M % size;
	int local_M = base + (rank < rem ? 1 : 0);

	int w = local_M + 2;
	char *grid = calloc((size_t)w * N, sizeof(char));
	if (!grid) {
		MPI_Abort(MPI_COMM_WORLD, 1);
	}

	for (int ly = 0; ly < N; ly++) {
		for (int lx = 1; lx < local_M; lx++) {
			grid[lx + ly * w] = (char)(rank + 1);
		}
	}

	MPI_Datatype col_type;
	MPI_Type_vector(N, 1, w, MPI_CHAR, &col_type);
	MPI_Type_commit(&col_type);

	int left = (rank > 0) ? rank - 1 : MPI_PROC_NULL;
	int right = (rank < size - 1) ? rank + 1 : MPI_PROC_NULL;

	MPI_Sendrecv(&grid[1], 1, col_type, left, 0,
		&grid[local_M + 1], 1, col_type, right, 0,
		MPI_COMM_WORLD, MPI_STATUS_IGNORE);

	MPI_Sendrecv(&grid[local_M], 1, col_type, right, 1,
		&grid[0], 1, col_type, left, 1,
		MPI_COMM_WORLD, MPI_STATUS_IGNORE);

	if (rank == 0 && local_M > 0) {
		printf("Rank 0: left halo column: %d\n", grid[0]);
		printf("Rank 0: first owned column: %d\n", grid[1]);
		printf("Rank 0: right halo column: %d\n", grid[local_M + 1]);
	}

	MPI_Type_free(&col_type);
	free(grid);
	MPI_Finalize();
	return 0;
}
