import matplotlib.pyplot as plt
import numpy as np


def create_charge_source(X: np.ndarray, Y: np.ndarray) -> np.ndarray:
    """Erzeugt den normierten Quellterm rho / epsilon für lokale Ladungen."""
    # Positives Ladungspaket oben links, negatives Ladungspaket unten rechts
    rho_over_eps_pos = 800.0 * np.exp(-((X - 0.32) ** 2 + (Y - 0.62) ** 2) / (2 * 0.08**2))
    rho_over_eps_neg = -800.0 * np.exp(-((X - 0.68) ** 2 + (Y - 0.38) ** 2) / (2 * 0.08**2))
    return rho_over_eps_pos + rho_over_eps_neg


def apply_boundary_conditions(phi: np.ndarray) -> None:
    """Setzt geerdete Dirichlet-Randbedingungen (0 V am Rand)."""
    phi[:, 0] = 0.0
    phi[:, -1] = 0.0
    phi[0, :] = 0.0
    phi[-1, :] = 0.0


def solve_poisson_jacobi_2d(
    nx: int = 101,
    ny: int = 101,
    max_iter: int = 10000,
    tol: float = 1e-6,
) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray, int, float]:
    """Löst die 2D-Poisson-Gleichung mit dem Jacobi-Verfahren."""
    x = np.linspace(0.0, 1.0, nx)
    y = np.linspace(0.0, 1.0, ny)
    X, Y = np.meshgrid(x, y)

    hx = x[1] - x[0]
    hy = y[1] - y[0]
    if not np.isclose(hx, hy):
        raise ValueError("Dieses Jacobi-Schema setzt gleiche Schrittweiten hx == hy voraus.")
    h2 = hx**2

    source = create_charge_source(X, Y)  # entspricht rho / epsilon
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
            + h2 * source[1:-1, 1:-1]
        )

        apply_boundary_conditions(phi)

        diff = float(np.max(np.abs(phi - phi_old)))
        iterations = k
        if diff < tol:
            break

    return X, Y, phi, source, iterations, diff


def plot_poisson_contour(
    X: np.ndarray,
    Y: np.ndarray,
    phi: np.ndarray,
    source: np.ndarray,
) -> None:
    """Visualisiert Potenzial-Konturen und die lokale Ladungsverteilung."""
    fig, ax = plt.subplots(figsize=(7.5, 5.8))

    # Gefüllte Potenzialflächen (Äquipotenzialbereiche)
    max_abs_phi = max(float(np.max(np.abs(phi))), 1e-9)
    levels_fill = np.linspace(-max_abs_phi, max_abs_phi, 31)
    cf = ax.contourf(X, Y, phi, levels=levels_fill, cmap="coolwarm")
    cbar = fig.colorbar(cf, ax=ax)
    cbar.set_label("Elektrostatisches Potenzial $\\phi$ (V)")

    # Äquipotentiallinien mit Beschriftung
    levels_lines = np.linspace(-0.8 * max_abs_phi, 0.8 * max_abs_phi, 9)
    cs = ax.contour(
        X,
        Y,
        phi,
        levels=levels_lines,
        colors="black",
        linewidths=0.85,
    )
    ax.clabel(cs, inline=True, fontsize=8, fmt="%0.1f V")

    # Lokale Ladungsverteilung als gestrichelte/gepunktete Umrisslinien einblenden
    max_src = float(np.max(np.abs(source)))
    if max_src > 0:
        ax.contour(
            X,
            Y,
            source,
            levels=[-0.5 * max_src, 0.5 * max_src],
            colors=["#00441b", "#40004b"],
            linestyles="--",
            linewidths=1.2,
        )

    ax.set_title("2D-Poisson-Gleichung mit lokaler Ladungsverteilung (Jacobi)")
    ax.set_xlabel("x (normiert)")
    ax.set_ylabel("y (normiert)")
    ax.set_aspect("equal")
    plt.tight_layout()
    plt.show()


if __name__ == "__main__":
    X, Y, phi, source, iters, final_diff = solve_poisson_jacobi_2d(
        nx=101, ny=101, max_iter=10000, tol=1e-6
    )
    print(f"Konvergiert nach {iters} Iterationen (max. Änderung: {final_diff:.2e})")
    plot_poisson_contour(X, Y, phi, source)
