import matplotlib.pyplot as plt
import numpy as np


def apply_boundary_conditions(phi: np.ndarray) -> None:
    """Setzt Dirichlet-Randbedingungen und den inneren Leiterblock in-place."""
    ny, nx = phi.shape
    phi[:, 0] = 100.0
    phi[:, -1] = -100.0
    phi[0, :] = 0.0
    phi[-1, :] = 0.0

    y0, y1 = int(0.35 * ny), int(0.65 * ny)
    x0, x1 = int(0.45 * nx), int(0.55 * nx)
    phi[y0:y1, x0:x1] = 0.0


def solve_jacobi_2d(
    nx: int = 101,
    ny: int = 101,
    max_iter: int = 5000,
    tol: float = 1e-6,
) -> tuple[np.ndarray, np.ndarray, np.ndarray, int, float]:
    """Löst die 2D-Laplace-Gleichung mit dem Jacobi-Verfahren."""
    phi = np.zeros((ny, nx), dtype=np.float64)
    apply_boundary_conditions(phi)

    diff = np.inf
    iterations = 0

    for k in range(1, max_iter + 1):
        phi_old = phi.copy()

        phi[1:-1, 1:-1] = 0.25 * (
            phi_old[1:-1, 2:]
            + phi_old[1:-1, :-2]
            + phi_old[2:, 1:-1]
            + phi_old[:-2, 1:-1]
        )

        # Feste Potenziale (Rand + innerer Leiter) sauber wiederherstellen
        apply_boundary_conditions(phi)

        diff = float(np.max(np.abs(phi - phi_old)))
        iterations = k
        if diff < tol:
            break

    x = np.linspace(0.0, 1.0, nx)
    y = np.linspace(0.0, 1.0, ny)
    X, Y = np.meshgrid(x, y)
    return X, Y, phi, iterations, diff


def plot_potential(X: np.ndarray, Y: np.ndarray, phi: np.ndarray) -> None:
    """Visualisiert das elektrostatische Potenzial mit Matplotlib contour."""
    fig, ax = plt.subplots(figsize=(7, 5.5))

    cf = ax.contourf(X, Y, phi, levels=25, cmap="coolwarm")
    cbar = fig.colorbar(cf, ax=ax)
    cbar.set_label("Elektrostatisches Potenzial $\\phi$ (V)")

    cs = ax.contour(
        X,
        Y,
        phi,
        levels=np.linspace(-100, 100, 11),
        colors="black",
        linewidths=0.9,
    )
    ax.clabel(cs, inline=True, fontsize=8, fmt="%0.0f V")

    ax.set_title("2D-Elektrostatisches Potenzial (Jacobi-Verfahren)")
    ax.set_xlabel("x (normiert)")
    ax.set_ylabel("y (normiert)")
    ax.set_aspect("equal")
    plt.tight_layout()
    plt.show()


if __name__ == "__main__":
    X, Y, phi, iters, final_diff = solve_jacobi_2d(
        nx=101, ny=101, max_iter=8000, tol=1e-6
    )
    print(f"Konvergiert nach {iters} Iterationen (max. Änderung: {final_diff:.2e})")
    plot_potential(X, Y, phi)
