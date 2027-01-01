from pathlib import Path
import cv2
import matplotlib.pyplot as plt

REPO_ROOT = Path(__file__).resolve().parents[2]
CAPTURES_DIR = REPO_ROOT / "captures"
OUT_DIR = REPO_ROOT / "captures_out"
KEYPOINTS_FILE = CAPTURES_DIR / "keypoints.txt"
CONF_THRESH = 0.30
SAVE_PDF = False  # Set True to also export vector PDFs for LaTeX

COCO_EDGES = [
    (0, 1), (0, 2), (1, 3), (2, 4),          # head
    (5, 6), (5, 7), (7, 9), (6, 8), (8, 10), # arms
    (5, 11), (6, 12), (11, 12),              # torso
    (11, 13), (13, 15), (12, 14), (14, 16),  # legs
]

def draw_skeleton(ax, kps, w, h, line_color="#0ea5e9", point_color="#16a34a"):
    for a, b in COCO_EDGES:
        if a in kps and b in kps:
            xa, ya, ca = kps[a]
            xb, yb, cb = kps[b]
            if ca >= CONF_THRESH and cb >= CONF_THRESH:
                ax.plot([xa * w, xb * w], [ya * h, yb * h],
                        color=line_color, linewidth=2.5, zorder=2)
    for _, (x, y, c) in kps.items():
        if c >= CONF_THRESH:
            ax.scatter(x * w, y * h, s=28, c=point_color,
                       edgecolors="white", linewidths=0.7, zorder=3)

def parse_line(line: str):
    parts = line.strip().split()
    batch_id = parts[0]
    frame_seq = int(parts[1])
    ts_ns = int(parts[2])
    bbox_conf = float(parts[3])
    kps = {}
    for tok in parts[4:]:
        jid, x, y, conf = tok.split(":")
        kps[int(jid)] = (float(x), float(y), float(conf))
    return batch_id, frame_seq, ts_ns, bbox_conf, kps

def main():
    if not KEYPOINTS_FILE.exists():
        raise FileNotFoundError(f"Missing {KEYPOINTS_FILE}")
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    count = 0
    for raw in KEYPOINTS_FILE.read_text().splitlines():
        if not raw.strip():
            continue
        batch_id, frame_seq, _, bbox_conf, kps = parse_line(raw)
        img_path = CAPTURES_DIR / f"{batch_id}_{frame_seq}.ppm"
        if not img_path.exists():
            print(f"Skipping missing image: {img_path}")
            continue

        bgr = cv2.imread(str(img_path))
        if bgr is None:
            print(f"Failed to read: {img_path}")
            continue
        rgb = cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB)
        h, w = rgb.shape[:2]

        fig, axes = plt.subplots(1, 3, figsize=(12, 4), dpi=200)

        axes[0].imshow(rgb)
        axes[0].set_title("(a) Input Frame", fontsize=11)

        axes[1].imshow(rgb)
        draw_skeleton(axes[1], kps, w, h)
        axes[1].set_title("(b) Skeleton Overlay", fontsize=11)

        axes[2].set_facecolor("white")
        draw_skeleton(axes[2], kps, w, h, line_color="#0369a1", point_color="#dc2626")
        axes[2].set_xlim(0, w)
        axes[2].set_ylim(h, 0)
        axes[2].set_aspect("equal")
        axes[2].set_title("(c) Extracted Skeleton", fontsize=11)

        for ax in axes:
            ax.set_xticks([])
            ax.set_yticks([])
            for spine in ax.spines.values():
                spine.set_edgecolor("#cbd5e1")
                spine.set_linewidth(0.8)

        fig.suptitle(f"batch={batch_id}  frame_seq={frame_seq}  conf={bbox_conf:.2f}",
                     fontsize=9, color="#475569")
        plt.tight_layout(pad=0.8)

        out_png = OUT_DIR / f"{batch_id}_{frame_seq}.png"
        plt.savefig(out_png, bbox_inches="tight", dpi=200)
        if SAVE_PDF:
            plt.savefig(OUT_DIR / f"{batch_id}_{frame_seq}.pdf", bbox_inches="tight")
        plt.close(fig)

        print(f"Saved {out_png}")
        count += 1

    print(f"Done — generated {count} image(s) in {OUT_DIR}/")

if __name__ == "__main__":
    main()
