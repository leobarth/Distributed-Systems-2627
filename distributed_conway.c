#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <mpi.h>
#include <stdlib.h>

#define M 40
#define N 20

int count_neighbours_local(const char *board, int x, int y, int local_M,
	int h) {
	int w = local_M + 2;
	int count = 0;
	// iterate over the neighbours (including halo columns 0 and local_M + 1)
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			// skip the "identity" index
			if (dx == 0 && dy == 0) {
				continue;
			}
			int nx = x + dx;
			int ny = y + dy;
			// check for out-of-bounds conditions
			if (nx >= 0 && nx < w && ny >= 0 && ny < h) {
				if (board[nx + ny * w] != 0) {
					count++;
				}
			}
		}
	}
	return count;
}

// Conway-rules with rulestring 'B3/S23', corresponding to integer 6152
char next_cell_state(char current_state, int neighbours) {
	int alive = (current_state != 0);

	if (alive && (neighbours == 2 || neighbours == 3)) {
		return 1;
	}
	if (!alive && neighbours == 3) {
		return 1;
	}
	return 0;
}

void exchange_halo(char *grid, int local_M, MPI_Datatype col_type,
	int left, int right, MPI_Comm comm) {
	MPI_Sendrecv(&grid[1], 1, col_type, left, 0,
		&grid[local_M + 1], 1, col_type, right, 0,
		comm, MPI_STATUS_IGNORE);

	MPI_Sendrecv(&grid[local_M], 1, col_type, right, 1,
		&grid[0], 1, col_type, left, 1,
		comm, MPI_STATUS_IGNORE);
}

void draw_board(const char *board, int step) {
    // moves to the start row and writes the step counter
    printf("Step: %4d\n", step);
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < M; x++) {
            printf("%c", board[x + y * M] ? '#' : '.');
        }
        printf("\n");
    }
    fflush(stdout);
}

int main(int argc, char **argv) {
	MPI_Init(&argc, &argv);

	int rank, size;
	MPI_Comm_rank(MPI_COMM_WORLD, &rank);
	MPI_Comm_size(MPI_COMM_WORLD, &size);

	int base = M / size;
	int rem = M % size;
	int local_M = base + (rank < rem ? 1 : 0);
	int col_start = rank * base + (rank < rem ? rank : rem);

	int w = local_M + 2;
	char *current = calloc((size_t)w * N, sizeof(char));
	char *next = calloc((size_t)w * N, sizeof(char));
	if (!current || !next) {
		MPI_Abort(MPI_COMM_WORLD, 1);
	}

    int init_cells[][2] = {
    	{9, 10}, {10, 9}, {10, 10}, {10, 11}, {11, 10}
    };
    for (size_t k = 0; k < sizeof(init_cells) / sizeof(init_cells[0]); k++) {
    	int gx = init_cells[k][0];
    	int gy = init_cells[k][1];
    	if (gx >= col_start && gx < col_start + local_M) {
    		int lx = (gx - col_start) + 1;
    		current[lx + gy * w] = 1;
    	}
    }

	MPI_Datatype col_type;
	MPI_Type_vector(N, 1, w, MPI_CHAR, &col_type);
	MPI_Type_commit(&col_type);

	int left = (rank > 0) ? rank - 1 : MPI_PROC_NULL;
	int right = (rank < size - 1) ? rank + 1 : MPI_PROC_NULL;

	char *local_owned = malloc((size_t)local_M * N);
	char *full_board = (rank == 0) ? malloc((size_t)M * N) : NULL;
	char *gathered = (rank == 0) ? malloc((size_t)M * N) : NULL;
	int *counts = (rank == 0) ? malloc((size_t)size * sizeof(int)) : NULL;
	int *displays = (rank == 0) ? malloc((size_t)size * sizeof(int)) : NULL;

	if (!local_owned || (rank == 0 && (!full_board || !gathered || !counts ||
		!displays))) {
		MPI_Abort(MPI_COMM_WORLD, 1);
	}

	if (rank == 0) {
		int offset = 0;
		for (int r = 0; r < size; r++) {
			int r_cols = base + (r < rem ? 1 : 0);
			counts[r] = r_cols * N;
			displays[r] = offset;
			offset += counts[r];
		}
	}

	// actual gameplay-loop
    int steps = 20;
    for (int i = 0; i < steps; i++) {
        for (int y = 0; y < N; y++) {
            for (int x = 0; x < local_M; x++) {
                local_owned[x + y * local_M] = current[(x + 1) + y * w];
            }
        }

		MPI_Gatherv(local_owned, local_M * N, MPI_CHAR, gathered, counts,
			displays, MPI_CHAR, 0, MPI_COMM_WORLD);

        if (rank == 0) {
        	int pos = 0;
        	for (int r = 0; r < size; r++) {
        		int r_cols = counts[r] / N;
        		int r_start = r * base + (r < rem ? r : rem);
        		for (int y = 0; y < N; y++) {
        			for (int c = 0; c < r_cols; c++) {
        				full_board[(r_start + c) + y * M] = gathered[pos++];
        			}
        		}
        	}
        	draw_board(full_board, i);
        }

        exchange_halo(current, local_M, col_type, left, right, MPI_COMM_WORLD);

        for (int ly = 0; ly < N; ly++) {
        	for (int lx = 1; lx <= local_M; lx++) {
        		int n = count_neighbours_local(current, lx, ly, local_M, N);
        		next[lx + ly * w] = next_cell_state(current[lx + ly * w], n);
        	}
        }

        char *tmp = current;
        current = next;
        next = tmp;

        if (rank == 0) {
        	usleep(300000);
        }
    }

	free(local_owned);
	free(full_board);
	free(gathered);
	free(counts);
	free(displays);
	MPI_Type_free(&col_type);
	free(current);
	free(next);
	MPI_Finalize();
    return 0;
}
