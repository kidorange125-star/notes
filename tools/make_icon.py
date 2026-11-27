"""Draws the pencil icon for notes and writes res/notes.ico (16..256 px)."""
from pathlib import Path
from PIL import Image, ImageDraw

S = 2048                      # working canvas (rotated, then cropped to S/2)
C = S // 2
L, W = 1150, 320              # pencil length and width before rotation
OUT = 18                      # outline width
INK = (38, 38, 42, 255)

def pencil():
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    x0, y0, y1 = C - L // 2, C - W // 2, C + W // 2
    cone, body_end, ferrule_end, end = x0 + 240, x0 + 850, x0 + 965, x0 + L

    # whole silhouette as outline first (drawn slightly larger)
    o = OUT
    d.polygon([(x0 - o * 1.6, C), (cone, y0 - o), (cone, y1 + o)], fill=INK)
    d.rounded_rectangle([cone - 2, y0 - o, end + o, y1 + o], radius=70, fill=INK)

    # wood cone + graphite tip
    d.polygon([(x0, C), (cone, y0), (cone, y1)], fill=(232, 196, 150, 255))
    tip = x0 + 95
    t = (tip - x0) / (cone - x0) * (W / 2)
    d.polygon([(x0, C), (tip, C - t), (tip, C + t)], fill=INK)

    # yellow body with three facets
    third = W / 3
    d.rectangle([cone, y0, body_end, y0 + third], fill=(255, 214, 64, 255))
    d.rectangle([cone, y0 + third, body_end, y0 + 2 * third], fill=(250, 186, 20, 255))
    d.rectangle([cone, y0 + 2 * third, body_end, y1], fill=(226, 152, 8, 255))

    # metal ferrule with rings
    d.rectangle([body_end, y0, ferrule_end, y1], fill=(196, 200, 208, 255))
    for k in (0.33, 0.66):
        x = body_end + (ferrule_end - body_end) * k
        d.rectangle([x - 7, y0, x + 7, y1], fill=(140, 146, 156, 255))

    # pink eraser, rounded end
    d.rounded_rectangle([ferrule_end - 60, y0, end, y1], radius=60, fill=(244, 128, 150, 255))
    d.rectangle([ferrule_end - 60, y0, ferrule_end, y1], fill=(196, 200, 208, 255))
    d.rectangle([ferrule_end - 4, y0, ferrule_end + 4, y1], fill=(140, 146, 156, 255))

    # tip points to bottom-left, like someone writing
    im = im.rotate(45, resample=Image.BICUBIC)
    q = S // 4
    return im.crop((q, q, S - q, S - q))  # 1024x1024

def main():
    root = Path(__file__).resolve().parent.parent
    (root / "res").mkdir(exist_ok=True)
    big = pencil()
    sizes = [256, 64, 48, 32, 24, 20, 16]
    frames = [big.resize((s, s), Image.LANCZOS) for s in sizes]
    frames[0].save(root / "res" / "notes.ico", sizes=[(s, s) for s in sizes],
                   append_images=frames[1:])
    big.resize((256, 256), Image.LANCZOS).save(root / "res" / "icon-256.png")
    # preview sheet so the small sizes can be eyeballed on light and dark
    sheet = Image.new("RGBA", (420, 200), (255, 255, 255, 255))
    sheet.paste((32, 32, 32, 255), (0, 100, 420, 200))
    x = 10
    for f in frames[1:]:
        for y in (18, 118):
            sheet.alpha_composite(f, (x, y))
        x += f.width + 14
    (root / "build").mkdir(exist_ok=True)
    sheet.save(root / "build" / "icon-preview.png")   # for eyeballing small sizes, not committed

if __name__ == "__main__":
    main()
