# Emuji Controller Lab

A Nintendo Switch homebrew test program for controllers, touch and motion. GPL-3.0-or-later.

- Every button, live, on a controller diagram, plus the raw button mask.
- Both sticks: position, dead zone circle (15%), maximum reach per direction (circularity), trail and values. Click a stick to reset its reach.
- Accelerometer and gyroscope values, with a level indicator.
- Touch points (up to ten) drawn where the fingers are, with their ids and coordinates.
- Vibration test, only when asked: tap the low or high pad, or click both sticks.
- Latency test (−): a beat every 0.75 s with a flash and/or a click (L/R chooses). Press any button or tap on the beat; the program shows how early or late each press was, the average and the spread. The average is the latency you perceive from the picture or the sound to the input.
- Frame time graph and a list of the last inputs with hold times.
- Hold + for 1.5 s to quit.

Texts in it, en, de, es, fr, ja, ko, pt, zh (system language, English otherwise).

Build: `../SwitchKit/build-nro.sh .` (see `../SwitchKit/README.md`).
