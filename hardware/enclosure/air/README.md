# Keyra Air

The [Keyra enclosure](../README.md) with air vents and a button that moves straight down. Same board, same
outside size, same USB opening, same snaps and the **same light ring**: every number that was printed and accepted
is read from [Keyra.scad](../Keyra.scad), not copied.

> **Not printed yet.** The geometry, clearances and stiffness below are computed. The accepted case stays in the
> parent folder until someone prints this one and confirms it.

<p align="center">
  <img src="previews/Air.jpg" width="49%" alt="Keyra Air: roof vents that echo the Contour, side grooves that grow toward the chip, the lit button">
  <img src="previews/Top.jpg" width="49%" alt="From above: two rings of rounded slots around the Contour, and the light ring">
</p>

## What is new

**Button.** BOOT sits 5.2 mm beside the cap's centre, so a cap on thin arms tips before it clicks. Here two stiff
links, one above the other, hinge at both ends like a parallelogram: the cap can only go straight down. The upper
link decides how firm the press is. Print all three and keep the one you like; the dots on it say which it is.

| Computed, PETG at 1.5 GPa | Accepted case | `Link_Light` • | `Link` •• | `Link_Firm` ••• |
|---|---:|---:|---:|---:|
| Resistance to tipping, left-right / front-back (N·mm/rad) | 84 / 96 | 882 / 1491 | 961 / 1516 | 1030 / 1534 |
| Force that returns the cap at rest | 0.09 N | 0.22 N | 0.27 N | 0.33 N |
| Spring force when BOOT is reached / at the stop | 0.50 / 0.61 N | 0.65 / 0.77 N | 0.80 / 0.95 N | 0.99 / 1.18 N |
| Peak stress at full travel (PETG yields near 45 MPa) | 9 MPa | 11 MPa | 11 MPa | 12 MPa |

Travel is unchanged: 0.70 mm to BOOT, 0.90 mm to the stop. RST stays covered.

<p align="center">
  <img src="previews/Button_Exploded.jpg" width="49%" alt="The button cartridge: cap, upper link, mechanism with the lower link">
  <img src="previews/Section.jpg" width="49%" alt="Cut through BOOT: both links, the post over the switch, and the fins above the chip module">
</p>

**Air.** Cool air enters low, through 8 slots on each side and 5 at the back. Warm air leaves through the roof, in
rounded slots that echo the Contour right above the chip module, and through the sides and back. Between the slots
the roof reaches down to 0.8 mm above the module as fins. No slot is near the LED, so its light stays in the ring.

**The vents do not make Keyra cooler in a way you would notice.** In a 3D simulation of the air and heat (0.5 W
assumed, on a wooden table) the chip settles about 21 °C above the room in both cases; the difference is smaller
than the simulation's own uncertainty of about 1 °C. Air moves too slowly in a space this small. What does help a
little is air under the case: four stick-on feet, 2.5 mm high, take off about 1.3 °C and stop it sliding.

**Lid.** The two front snaps are whole. In the accepted case a pocket for the old mechanism cuts through most of
their arms. That also ends the slicer's "floating regions" warning, and the widest overhang in the lid drops from 1.95 to 0.5 mm.

<p align="center">
  <img src="previews/Vents.jpg" width="49%" alt="The back: five tall vents, and the roof vents around the Contour">
  <img src="previews/Exploded.jpg" width="49%" alt="All parts apart: lid, ring, cap, links, mechanism, board, base">
</p>

## Print

Print the button first and press it in your hand before you spend time on the case.

| File | What it is | Time, weight |
|---|---|---|
| [print/1_Button_PETG.3mf](print/1_Button_PETG.3mf) | Mechanism, cap and the three links. The same for both versions | 2 h 27 min, 8.7 g |
| [print/2_Case_Cable_PETG.3mf](print/2_Case_Cable_PETG.3mf) | Base and lid for a USB-C cable | 4 h 22 min, 17.6 g |
| [print/2_Case_Dongle_PETG.3mf](print/2_Case_Dongle_PETG.3mf) | Base and lid for the coupler version (its limits: [../README.md](../README.md#two-versions)) | 5 h 13 min, 22.8 g |
| [../print/02_Light_Ring_PETG.3mf](../print/02_Light_Ring_PETG.3mf) | The light ring. **A ring you already have fits.** | 14 min, 0.6 g |
| [stl/](stl) | The same parts, flat on the bed, for any slicer | |
| [Keyra_Air.step](Keyra_Air.step) | The assembly, for any CAD program | |
| [keyra_air.py](keyra_air.py) | The source. Change a number at the top, run it, and it rewrites all of the above | |

PETG, 0.4 mm nozzle, 0.10 mm layers (0.20 mm first), 5 walls, 100 % infill, **no supports**: the accepted print's own
settings. Times and weights are from Flash Studio 1.7.24 for the AD5X, which slices all three without a warning.

## Assemble

Unplug USB first.

1. Push `Link` down onto `Mechanism`: two pins at the front, the round collar at the back. It should be snug.
2. Turn the cap so its post meets the small hole, and press until its four feet click. Press it a few times: it
   should go straight down and come back by itself.
3. Lid face-down on a cloth, light ring in, then the cartridge, arrow toward USB.
4. Board in with its components down and the antenna at the back. For the dongle, fit the coupler now.
5. Base on top; press near the four snaps.
6. Plug in USB **without touching the button** and check that Keyra starts normally, then press 20 times,
   at the centre and at the edges.

Too light or too firm? Swap `Link` in step 1 for one of the other two.

## Checks

`keyra_air.py` refuses to write files when parts collide, at rest or anywhere in the press, and
`tools/check_enclosure.py` (in CI) makes sure the print files are closed meshes made from the current source.
The assembly order, overhangs,
stiffness and airflow were checked by computer when this version was made. Not verified: real PETG shrinkage and
friction, the real height of the BOOT switch, long-term wear, and real temperatures. The vents also let dust and splashes in.

---

<div dir="rtl">

## بالعربي

نفس علبة Keyra المجرّبة بنفس القياسات الخارجية وفتحة USB والأقفال **وحلقة الضوء نفسها**، مع فتحات للهواء وزر ينزل
بشكل مستقيم. **لم تُطبع بعد:** الأرقام محسوبة، والعلبة المجرّبة باقية في المجلد الأعلى.

- **الزر:** رابطان صلبان فوق بعض يخلّيان الزر ينزل عدلاً بدون ميلان، ومقاومة الميلان أعلى بأكثر من عشر مرات.
  المشوار نفسه: 0.70 مم ثم 0.90 مم. وزر RST يبقى مغطّى.
- **قوة الضغطة:** ثلاثة روابط تختار منها، والنقاط عليها تميّزها: نقطة للخفيف، نقطتان للعادي، ثلاث للقوي.
- **الهواء:** يدخل من الأسفل (8 فتحات بكل جانب و5 بالخلف) ويخرج من السقف فوق الشريحة، من فتحات على شكل أصداء الشعار.
  **الفتحات وحدها لا تبرّد بشكل محسوس:** بالمحاكاة الشريحة أسخن من الغرفة بحوالي 21 درجة في العلبتين. أربع أقدام
  لاصقة بارتفاع 2.5 مم تنزّل حوالي 1.3 درجة وتمنع الانزلاق.
- **الغطاء:** القفلان الأماميان صارا كاملين وأقوى، واختفى تحذير المناطق العائمة من برنامج التقطيع.
- **الطباعة:** PETG، طبقات 0.10 مم، 5 جدران، تعبئة 100٪، بلا دعامات. اطبع `1_Button` أولاً (ساعتان و27 دقيقة) وجرّب
  الضغطة بيدك، ثم `2_Case_Cable` (4 ساعات و22 دقيقة).

**التركيب** (افصل USB أولاً):

1. اكبس `Link` على `Mechanism`: المسماران من الأمام، والطوق الدائري من الخلف.
2. طابق ساق الزر مع الفتحة الصغيرة واضغط حتى تدخل الأقدام الأربعة. جرّب الضغط: ينزل عدلاً ويرجع وحده.
3. الغطاء مقلوب على قماش، ثم حلقة الضوء، ثم مجموعة الزر والسهم باتجاه USB.
4. اللوحة ومكوّناتها للأسفل، والهوائي للخلف. لنسخة الدونغل ركّب المحوّل الآن.
5. القاعدة فوقها، واضغط قرب الأقفال الأربعة.
6. وصّل USB **بدون لمس الزر** وتأكد أن Keyra يبدأ طبيعياً، ثم اضغط 20 مرة بالوسط والأطراف.

إذا كانت الضغطة خفيفة أو قوية عليك، بدّل `Link` بواحد من الرابطين الآخرين.

</div>
