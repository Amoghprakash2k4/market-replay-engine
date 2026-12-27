"""Draws docs/images/p99_by_change.png from docs/m3_steps.csv. Needs matplotlib."""

import csv
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

DOCS = Path(__file__).resolve().parent.parent / "docs"

with open(DOCS / "m3_steps.csv", newline="") as file:
    rows = list(csv.DictReader(file))

names = [row["step"] for row in rows][::-1]
p99 = [int(row["p99_ns"]) for row in rows][::-1]

figure, axes = plt.subplots(figsize=(8, 3.6))
bars = axes.barh(names, p99, color="#3b5bdb", height=0.62)
axes.bar_label(bars, labels=[f"{value:,}" for value in p99], padding=4, color="#1f2328")
axes.set_title("p99 time per message after each change (ns, lower is better)", loc="left")
axes.set_xlim(0, max(p99) * 1.12)
axes.xaxis.set_visible(False)
axes.tick_params(left=False)
axes.spines[:].set_visible(False)
figure.tight_layout()
(DOCS / "images").mkdir(exist_ok=True)
figure.savefig(DOCS / "images" / "p99_by_change.png", dpi=170)
