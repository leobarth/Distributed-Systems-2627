#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <stdbool.h>
#include <termios.h>

#define M 40
#define N 20

int count_neighbours(const char *board, int x, int y) {
	int count = 0;

	// iterate over the neighbours
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			// skip the "identity" index
			if (dx == 0 && dy == 0) {
				continue;
			}

			int nx = x + dx;
			int ny = y + dy;

			// check for out-of-bounds conditions
			if (nx >= 0 && nx < M && ny >= 0 && ny < N) {
				if (board[nx + ny * M] != 0) {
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

// helper to aid with presentation
int get_cursor_row(void) {
	// copy the current terminal configuration from STDIN_FILENO to raw
    struct termios orig, raw;
    if (tcgetattr(STDIN_FILENO, &orig) != 0) {
        return 1;
    }
    raw = orig;

	// deactivate row buffering (ICANON) and ECHO to make \x1b[29;1R readable
	// immediately
    raw.c_lflag &= ~(ICANON | ECHO);
    // wait for at least one byte
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
        return 1;
    }

	// send the CPR (Cursor Position Report) request to stdout and clear the
	// output buffer using fflush, the terminal answers with
	// \x1b[<row>;<column>R over the stdin
    printf("\x1b[6n");
    fflush(stdout);

	// read out the terminal answer to save the row and column values

	char buf[32] = {0};
    int idx = 0;
    int ch;
    // skip over file contents up to the initiation indicator '\x1b'
    while ((ch = getchar()) != EOF) {
        if (ch == '\x1b') {
            break;
        }
    }
	// write contents of answer into buf
    if (ch != EOF) {
        while (idx < (int)sizeof(buf) - 1 && (ch = getchar()) != EOF) {
            buf[idx++] = (char)ch;
            if (ch == 'R') {
                break;
            }
        }
        buf[idx] = '\0';
    }

    // reset the original terminal configuration
    tcsetattr(STDIN_FILENO, TCSANOW, &orig);

	// readout and return row by parsing buf
    int row = 1, col = 0;
    if (sscanf(buf, "[%d;%dR", &row, &col) == 2) {
        return row;
    }
    return 1;
}

void draw_board(const char *board, int step, int start_row) {
    // moves to the start row and writes the step counter
    printf("\x1b[%d;1HStep: %4d\n", start_row, step);
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < M; x++) {
            printf("%c", board[x + y * M] ? '#' : ' ');
        }
        printf("\n");
    }
    fflush(stdout);
}

int main(void) {
    char current[M * N] = {0};
    char next[M * N] = {0};

    // blinker in the middle
    current[9 + 10 * M] = 1;
    current[10 + 9 * M] = 1;
    current[10 + 10 * M] = 1;
    current[10 + 11 * M] = 1;
    current[11 + 10 * M] = 1;

    // reserve space for the N rows of the board, and one extra for the step
    // counter by moving the cursor down with printf("\n")
    int total_lines = N + 1;
    for (int i = 0; i < total_lines; i++) {
        printf("\n");
    }
    fflush(stdout);

    // move the cursor back up and remember the start row
    printf("\x1b[%dA", total_lines);
    int start_row = get_cursor_row();

    // deactivate auto-wrapping
    printf("\x1b[?7l");
    fflush(stdout);

	// actual gameplay-loop
    int steps = 20;
    for (int i = 0; i < steps; i++) {
        draw_board(current, i, start_row);

        for (int y = 0; y < N; y++) {
            for (int x = 0; x < M; x++) {
                int n = count_neighbours(current, x, y);
                next[x + y * M] = next_cell_state(current[x + y * M], n);
            }
        }

        memcpy(current, next, M * N * sizeof(char));
        usleep(300000);
    }

    // reactivate auto-wrapping and move cursor to right after the board
    printf("\x1b[?7h\x1b[%d;1H\n", start_row + total_lines);
    fflush(stdout);
    return 0;
}
