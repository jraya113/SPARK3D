import math, struct, subprocess, wave
from PIL import Image, ImageDraw
from reportlab.pdfgen import canvas
def screws(name, text):
    im = Image.new("RGB", (640, 480), "white"); d = ImageDraw.Draw(im)
    d.rectangle((60, 40, 580, 430), fill="#c8d4e0", outline="#203040", width=4)
    for n, (x, y) in enumerate([(125, 365), (515, 365), (515, 105), (125, 105)], 1):
        d.ellipse((x-32, y-32, x+32, y+32), fill="#f0b040" if text else "white", outline="#203040", width=4)
        if text: d.text((x-9, y-18), str(n), fill="black", font_size=34)
    im.save("media/" + name, optimize=True)
screws("holes.png", False); screws("order.png", True)
im = Image.new("RGB", (480, 160), "white"); d = ImageDraw.Draw(im)
d.rounded_rectangle((130, 62, 460, 98), 14, fill="#606870"); d.ellipse((30, 30, 130, 130), fill="#404850"); d.rectangle((58, 58, 102, 102), fill="white")
im.save("media/wrench.png", optimize=True)
c = canvas.Canvas("media/cover_drawing.pdf", pagesize=(420, 297), invariant=1)
for page, (name, h) in enumerate([("Cover", 6), ("Housing", 12), ("Gasket", 1)], 1):
    c.setFont("Helvetica", 14); c.drawString(20, 20, f"{name}, 80 x 60 x {h} mm, page {page} of 3"); c.rect(90, 60, 240, 180)
    for x in (120, 300):
        for y in (90, 210): c.circle(x, y, 9)
    c.showPage()
c.save()
with wave.open("media/click.wav", "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
    w.writeframes(b"".join(struct.pack("<h", int(20000*math.exp(-(i % 8000)/300)*math.sin(i*0.9))) for i in range(16000)))
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi", "-i", "color=white:s=320x240:r=15:d=3", "-f", "lavfi", "-i", "color=steelblue:s=200x30:r=15:d=3",
  "-filter_complex", "[0]drawbox=60:180:200:40:gray:fill[b];[b][1]overlay=60:'min(20+t*50,150)'", "-pix_fmt", "yuv420p", "-map_metadata", "-1", "-fflags", "+bitexact", "media/lower_cover.mp4"], check=True)
