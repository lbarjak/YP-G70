# Photos

The README has a **Photos** section that is intentionally empty: the two images are
the owner's to supply, and no placeholder or broken link is committed.

## What to supply

| File | Content | Why |
|---|---|---|
| `yp-g70-hmi.jpg` | front of the device, HMI running | shows the real panel, with the Android status bar still above the application area |
| `yp-g70-back.jpg` | rear of the device | shows the hardware as-is; **must be redacted** (below) |

Optional, only if the owner wants it: a photo of the PLC/relay cabinet.

## Before the photo goes in

1. **Redact the rear serial number** and any sticker that identifies the unit
   (IMEI/serial, MAC label, asset tag). A solid rectangle over the digits is enough;
   do not blur, blur is reversible.
2. **Strip metadata**: `exiftool -all= yp-g70-back.jpg` (or any tool that removes EXIF,
   GPS and thumbnail). Check with `exiftool yp-g70-back.jpg` that nothing remains.
3. **No private background.** Crop or reshoot if the frame includes a screen with
   messages, a desk with papers, a network name, or a person's face.
4. **Resolution**: roughly 1000–1600 px on the long edge is plenty for a README;
   keep the file under ~500 KB.
5. Add the two files here, then add the two `![...](docs/images/...)` lines to the
   README's Photos section — that is the only edit the README needs.

## If a photo is never supplied

Nothing breaks: the README states the images are pending and the layout does not
reference them. Do not commit a rendered mock-up in their place — a mock-up of a
physical result is exactly the kind of claim this project avoids.
