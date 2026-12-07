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

int get_cursor_row(void) {
    struct termios orig, raw;
    if (tcgetattr(STDIN_FILENO, &orig) != 0) {
        return 1;
    }

    raw = orig;
    /* Zeilenpufferung (ICANON) und Echo aus, damit \x1b[29;1R sofort lesbar ist */
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) {
        return 1;
    }

    printf("\x1b[6n");
    fflush(stdout);

    char buf[32] = {0};
    int idx = 0;
    int ch;

    while ((ch = getchar()) != EOF) {
        if (ch == '\x1b') {
            break;
        }
    }

    if (ch != EOF) {
        while (idx < (int)sizeof(buf) - 1 && (ch = getchar()) != EOF) {
            buf[idx++] = (char)ch;
            if (ch == 'R') {
                break;
            }
        }
        buf[idx] = '\0';
    }

    /* Ursprünglichen Terminalzustand sofort wiederherstellen */
    tcsetattr(STDIN_FILENO, TCSANOW, &orig);

    int row = 1, col = 0;
    if (sscanf(buf, "[%d;%dR", &row, &col) == 2) {
        return row;
    }
    return 1;
}

void draw_board(const char *board, int step, int start_row) {
    /* Springt exakt auf die Startzeile unterhalb der Kommandozeile */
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

    /* Blinker in der Mitte */
    current[9 + 10 * M] = 1;
    current[10 + 9 * M] = 1;
    current[10 + 10 * M] = 1;
    current[10 + 11 * M] = 1;
    current[11 + 10 * M] = 1;

    /* Platz für "Step: ..." + N Zeilen Spielfeld schaffen, damit nichts scrollt */
    int total_lines = N + 1;
    for (int i = 0; i < total_lines; i++) {
        printf("\n");
    }
    fflush(stdout);

    /* Hoch auf die erste Zeile des reservierten Bereichs gehen und Zeile abfragen */
    printf("\x1b[%dA", total_lines);
    int start_row = get_cursor_row();

    /* Zeilenumbruch während des Zeichnens aus */
    printf("\x1b[?7l");
    fflush(stdout);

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

    /* Zeilenumbruch wieder an und Cursor sauber unter das Spielfeld setzen */
    printf("\x1b[?7h\x1b[%d;1H\n", start_row + total_lines);
    fflush(stdout);
    return 0;
}
