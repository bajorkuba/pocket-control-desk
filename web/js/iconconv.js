// Converts an uploaded image into the device's compact ".pci" icon format:
//   "PCI1" | u16 w | u16 h | u8 format | u8 0 | pixels
//   format 0: A8 alpha mask (monochrome icons, tinted on the device)
//   format 1: RGB565 little endian + A8 alpha plane (colour icons)
export async function convertIcon(file, size = 48) {
  const bmp = await createImageBitmap(file);
  const c = document.createElement("canvas");
  c.width = c.height = size;
  const ctx = c.getContext("2d");
  const s = Math.min(size / bmp.width, size / bmp.height);
  const w = Math.round(bmp.width * s), hgt = Math.round(bmp.height * s);
  ctx.drawImage(bmp, (size - w) / 2, (size - hgt) / 2, w, hgt);
  const px = ctx.getImageData(0, 0, size, size).data;
  // Monochrome if all visible pixels are (nearly) the same colour.
  let mono = true, ref = null;
  for (let i = 0; i < px.length; i += 4) {
    if (px[i + 3] < 32) continue;
    const v = [px[i], px[i + 1], px[i + 2]];
    if (!ref) ref = v;
    else if (Math.abs(v[0] - ref[0]) + Math.abs(v[1] - ref[1]) + Math.abs(v[2] - ref[2]) > 60) { mono = false; break; }
  }
  const n = size * size;
  const out = new Uint8Array(10 + n * (mono ? 1 : 3));
  out.set([80, 67, 73, 49, size & 255, size >> 8, size & 255, size >> 8, mono ? 0 : 1, 0]);
  for (let i = 0; i < n; i++) {
    const r = px[i * 4], g = px[i * 4 + 1], b = px[i * 4 + 2], a = px[i * 4 + 3];
    if (mono) out[10 + i] = a;
    else {
      const v = ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
      out[10 + i * 2] = v & 255;
      out[11 + i * 2] = v >> 8;
      out[10 + n * 2 + i] = a;
    }
  }
  return { bytes: out, preview: c, mono };
}

export function toBase64(bytes) {
  let s = "";
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
