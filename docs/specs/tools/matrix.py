"""Run matrix for the reference case: flows, Reynolds numbers and rough pressure-drop estimates.
Estimates use the formulas written in spec 2D (apparent friction, Shah-London fRe for a square duct).
Water properties near 300 K are typed in here; they are for sizing only, not results.
usage: python -I matrix.py
"""
import math

rho, mu, cp, k = 996.6, 8.54e-4, 4181.0, 0.610   # water near 300 K, 2 bar (handbook values)
Pr = mu * cp / k
N, w, d, Lc = 8, 0.004, 0.004, 0.070
A = w * d
Dh = 4 * A / (2 * (w + d))
a = min(w, d) / max(w, d)
fReD = 96 * (1 - 1.3553 * a + 1.9467 * a**2 - 1.7012 * a**3 + 0.9564 * a**4 - 0.2537 * a**5)  # Darcy
nuH1 = 8.235 * (1 - 2.0421 * a + 3.0853 * a**2 - 2.4765 * a**3 + 1.0578 * a**4 - 0.1861 * a**5)
print(f"Pr={Pr:.2f}  A={A*1e6:.1f} mm2  Dh={Dh*1e3:.2f} mm  fRe_D={fReD:.1f}  Nu_H1={nuH1:.2f}")

lo, hi, n = 0.010, 0.040, 8
r = (hi / lo) ** (1 / (n - 1))
flows = [lo * r**i for i in range(n)]
print("ratio per step:", round(r, 4), " span:", hi / lo)
for i, m in enumerate(flows, 1):
    mc = m / N
    G = mc / A
    V = G / rho
    Re = G * Dh / mu
    f_fd = fReD / Re                       # Darcy, laminar
    x = Lc
    # spec 2D: F(x) = x*f_app = sqrt(13.76^2 * x*Dh/Re + (f_fd*x)^2); dP = F*G^2/(2*rho*Dh)
    F = math.sqrt(13.76**2 * x * Dh / Re + (f_fd * x) ** 2)
    dp_app = F * G * G / (2 * rho * Dh)
    dp_fd = f_fd * x / Dh * G * G / (2 * rho)
    dp_ports = 1.5 * G * G / (2 * rho)
    Lh = 0.05 * Re * Dh
    print(f"TW-P{i:02d}  mdot={m:.4f} kg/s  V={V:.3f} m/s  Re={Re:6.0f}  dP_fd={dp_fd:6.1f}  dP_app={dp_app:6.1f}  ports(1.5 heads)={dp_ports:6.1f} Pa  L_h={Lh*1e3:5.0f} mm")

print("heated runs")
for name, Q, m in [("TW-R01", 100, 0.010), ("TW-R02", 200, 0.020), ("TW-R03", 300, 0.040)]:
    mc = m / N
    Re = mc / A * Dh / mu
    dT = Q / (m * cp)
    Lt = 0.05 * Re * Pr * Dh
    flux = Q / (0.02 * 0.02) / 1e4
    print(f"{name}  Q={Q} W  mdot={m:.3f}  Re={Re:.0f}  coolant rise={dT:.2f} K  flux={flux:.0f} W/cm2  thermal entry length={Lt*1e3:.0f} mm")
