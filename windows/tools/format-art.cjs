// Утверждённая геометрия значков форматов Windows. Экспортёр выбирает рисунок по размеру.
const formats = [
  ["ZIP", "73dfff 2495f7 1052c4 142977"],
  ["7Z", "d7abff 985ef6 6336cd 371c82"],
  ["RAR", "ff9b9c f74d72 c01c51 711045"],
  ["CAB", "6df8ca 1dc6a1 018471 065053"],
  ["TAR", "ffdf85 f6a139 d56217 843518"],
  ["GZ", "c0f58d 6fcc47 25854b 135139"],
  ["XZ", "99bbff 5e7dff 3342c9 23267b"],
  ["ZST", "84f7f9 14bdd6 007caa 054379"],
  ["BZ2", "ffadf1 e654c7 a31e8d 67165f"],
  ["LZ4", "ffbd83 ff7942 e03b21 95242b"],
  ["ISO", "80e8ff 439be7 2754ae 1e2e68"],
  ["DMG", "e8c1ff ab84df 7154af 432869"],
  ["IMG", "86f0da 29b6be 126881 0b4158"],
  ["WIM", "a6caff 5185fc 374cc6 212877"],
  ["SFX", "ffcf98 df866d 934b60 48223d"],
];
const aliases = {
  "TAR.GZ": "TGZ",
  "TAR.XZ": "TXZ",
  "TAR.BZ2": "TBZ · TBZ2",
  GZ: "GZIP",
};
const groups = [
  formats.slice(0, 5),
  formats.slice(5, 10).map(([n, c]) => ["TAR." + n, c]),
  formats.slice(5, 10),
  formats.slice(10),
];
const path = (d, fill, extra = "") =>
  `<path d="${d}" fill="${fill}" ${extra}/>`;
const rect = (x, y, w, h, r, f, extra = "") =>
  `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" fill="${f}" ${extra}/>`;
const circle = (x, y, r, f) =>
  `<circle cx="${x}" cy="${y}" r="${r}" fill="${f}"/>`;
// Тесьма окрашена в тон корпуса. Кольцо соединяет язычок с кареткой.
function clasp(x, y, k, g, medium, bottom) {
  const h = (bottom - y) / k,
    pitch = medium ? 6 : 4.5;
  let seam =
    rect(-10, 0, 20, h, 0, g("side"), 'opacity=".58"') +
    rect(-6, 0, 12, h, 0, "#27172c48");
  for (let i = 0; i * pitch < h - 3; i++)
    seam += rect(i % 2 ? -1 : -6, i * pitch, 7, pitch * 0.8, 1, "#fff2dbb0");
  if (bottom < 100) seam += rect(-10, h - 4, 20, 5, 2, g("tooth"));
  const slider = "M-12 6Q-14 0 -6 0H6Q14 0 12 6L9 17Q8 21 0 21T-9 17Z";
  const pull =
    "M-6 4Q-6 1 -3 1H3Q6 1 6 4L10 31Q10 35 6 35H-6Q-10 35 -10 31Z M-3 20L-4 28Q-4 30 -2 30H2Q4 30 4 28L3 20Z M-3 6V11H3V6Z";
  return (
    `<g transform="translate(${x} ${y}) scale(${k})">${seam}<g transform="translate(0 ${medium ? 10 : 13})">` +
    path(slider, "#29172560", 'transform="translate(0 2)"') +
    path(slider, g("rose"), 'stroke="#ffebcb" stroke-width=".9"') +
    rect(-6, 3, 12, 12, 4, "#553543") +
    `<g transform="translate(0 6) rotate(-8)">` +
    path(
      pull,
      "#2d172968",
      'fill-rule="evenodd" transform="translate(1 2.8)"',
    ) +
    path(
      pull,
      g("gold"),
      'fill-rule="evenodd" stroke="#ffebcf" stroke-width="1"',
    ) +
    "</g>" +
    rect(
      -2.8,
      2,
      5.6,
      11,
      2.7,
      g("tooth"),
      'stroke="#966758" stroke-width=".7"',
    ) +
    "</g></g>"
  );
}
// Пиксельная сетка 16 и 32. Силуэты, швы и блики заданы в физических пикселях.
function compact(i, size, g, a, b, c, d) {
  const big = size === 32,
    paper = i >= 10 && i < 15,
    disk = i >= 15 && i < 19,
    exe = i === 19;
  const R = rect,
    P = path,
    B = g("body"),
    S = g("side"),
    L = g("paper");
  let art = "";
  if (!big) {
    if (paper)
      art =
        P("M2 2Q2 1 3 1H10L14 5V14Q14 15 13 15H3Q2 15 2 14Z", B) +
        P("M10 1V5H14Z", L);
    else if (disk)
      art =
        (i === 15
          ? circle(8, 7, 6, g("disc"))
          : R(2, 1, 12, 10, 2, g("disc"))) +
        [
          circle(8, 7, 2, d),
          R(4, 4, 8, 2, 1, c),
          circle(8, 6, 4, c) + circle(8, 6, 2, a),
          R(3, 2, 10, 6, 1, b) + P("M8 2V8M3 5H13", "none", 'stroke="white"'),
        ][i - 15] +
        R(1, 8, 14, 7, 1, B);
    else if (exe) art = R(1, 1, 14, 14, 3, B) + P("M4 5L9 8L4 11Z", "#fff5db");
    else {
      art =
        [
          P("M1 8V3Q1 2 2 2H6L8 4H14V8Z", S),
          P("M1 7L4 2H12L15 7Z", S),
          R(2, 1, 12, 7, 2, c),
          R(5, 1, 6, 4, 1, d) + R(6, 2, 4, 2, 0, L),
        ][i] || R(2, 2, 12, 5, 1, S);
      art += R(1, 4, 14, 9, 2, a) + R(0, 5, 16, 10, 2, B);
      if (i > 0)
        art +=
          i === 1
            ? P("M2 7H7L4 12H2L5 8H2Z", "#ffffffc9")
            : R(2, 7, 5, 1, 0, "#ffffffbe");
    }
    const x = paper ? 5 : 11,
      y = paper ? 1 : disk ? 8 : exe ? 1 : 5,
      end = 15;
    return (
      art +
      R(x - 1, y, 3, end - y, 0, "#311c3966") +
      R(x, y, 1, end - y, 0, "#f6dac1") +
      R(x - 1, y + 1, 3, 4, 1, "#6a4247") +
      R(x - 1, y + 1, 3, 3, 0.6, "#ffddb2") +
      R(x, y + 2, 1, 1, 0, "#855749")
    );
  }
  if (paper)
    art =
      P("M4 5Q4 2 7 2H20L28 10V27Q28 30 25 30H7Q4 30 4 27Z", B) +
      P("M20 2V8Q20 10 22 10H28Z", L) +
      mark(i - 9, 14, 20, 0.31, "#ffffffce");
  else if (disk) {
    art =
      (i === 15
        ? circle(16, 14, 13, g("disc"))
        : R(4, 2, 24, 20, 4, g("disc"))) +
      [
        circle(16, 14, 5, c) + circle(16, 14, 3, L),
        R(8, 8, 16, 3, 1, d),
        circle(16, 12, 9, c) + circle(16, 12, 7, L) + circle(16, 12, 3, d),
        R(6, 4, 20, 13, 1, b) +
          P("M16 4V17M6 10H26", "none", 'stroke="white" stroke-width="2"'),
      ][i - 15] +
      R(1, 16, 30, 14, 3, B) +
      R(4, 22, 10, 2, 1, "#ffffffba");
  } else if (exe)
    art = R(2, 2, 28, 28, 6, B) + P("M8 10L17 16L8 22Z", "#fff0cb");
  else {
    art =
      [
        P("M2 14V7Q2 4 5 4H12L16 8H29V14Z", S),
        P("M1 14L6 4H26L31 14Z", S),
        R(4, 2, 24, 18, 3, b),
        R(10, 3, 12, 10, 2, d) + R(12, 5, 8, 6, 1, L),
      ][i] || R(4, 3, 24, 16, 3, S);
    art += R(2, 7, 28, 15, 3, i === 2 ? d : a) + R(1, 10, 30, 19, 3, B);
    if (i >= 5) art += mark(i - 4, 4, 16, 0.36, "#fffeee");
    else if (i === 1) art += P("M5 15H15L9 25H6L11 17H5Z", "white");
    else if (i === 2) art += R(4, 15, 10, 2, 1, L) + R(4, 19, 8, 2, 1, L);
    else if (i > 2) art += R(4, 15, 11, 4, 1, c) + R(6, 16, 7, 2, 1, L);
  }
  const x = paper ? 10 : 23,
    y = paper || exe ? 2 : disk ? 16 : 10,
    end = paper || exe || disk ? 30 : 29;
  art += R(x - 2, y, 4, end - y, 0, "#35163280");
  for (let j = y; j < end; j += 2)
    art += R(x - 2 + (j % 4) / 2, j, 2, 1, 0, "#ffeece");
  return (
    art +
    R(x - 3, y + 2, 6, 6, 2, g("rose")) +
    R(x - 2, y + 4, 4, 7, 1, g("gold")) +
    R(x - 1, y + 8, 2, 2, 0.5, "#725049")
  );
}
// Парный узор на контейнере TAR и отдельном потоке с тем же алгоритмом.
function mark(i, x, y, scale, fill) {
  const line = [
    "M2 12H36",
    "M2 9Q6 2 11 8T21 8T33 8M2 18Q6 11 11 17T21 17T33 17",
    "M3 4L15 20M3 20L15 4M22 4L34 20M22 20L34 4",
    "M2 19L13 5H22L11 19H22L34 5",
    "M2 6H14 M2 18H14 M22 6H34 M22 18H34",
    "M2 19L13 5M13 19L24 5M24 19L35 5",
  ][i];
  return path(
    line,
    "none",
    `stroke="${fill}" stroke-linecap="round" stroke-linejoin="round" stroke-width="4.6" transform="translate(${x} ${y}) scale(${scale})"`,
  );
}
/// Генерирует самостоятельный SVG для заданного формата и оптического размера.
function icon(label, palette, index, size) {
  const [a, b, c, d] = palette.split(" ").map((hex, i) => {
      const rgb = hex.match(/../g).map((v) => parseInt(v, 16));
      const grey = rgb[0] * 0.3 + rgb[1] * 0.5 + rgb[2] * 0.2;
      return (
        "rgb(" +
        rgb
          .map((v) =>
            Math.round(0.71 * v + 0.2 * grey + 0.09 * [210, 153, 118, 83][i]),
          )
          .join(",") +
        ")"
      );
    }),
    id = "z" + index + "s" + size,
    mini = size === 64;
  const g = (n) => "url(#" + id + n + ")";
  const grad = (n, colors, x = 1, y = 1) =>
    `<linearGradient id="${id + n}" x2="${x}" y2="${y}">${colors.map((color, i) => `<stop offset="${i / (colors.length - 1)}" stop-color="${color}"/>`).join("")}</linearGradient>`;
  const defs =
    grad("body", [a, b, c, d], 0.55, 1.2) +
    grad("top", [b, a, b], 1, 0.4) +
    grad("side", [c, d], 0, 1) +
    grad("edge", ["#ffffffbb", "#ffffff20", "#00000021"], 0.4, 1) +
    grad("paper", ["#fff", "#efeaff", "#bebcde"], 0.25, 1) +
    grad("rose", ["#ffe3ca", "#cc9181", "#94586b", "#563043"]) +
    grad("gold", ["#fff1dd", "#f2cba2", "#dca078", "#f9dfbd"], 0.8, 0.8) +
    grad("tape", ["#351b32", "#6c3a54", "#402039"], 1, 0) +
    grad("tooth", ["#ffe7cb", "#b88777"], 0, 1) +
    grad("disc", [
      "#edfaff",
      a,
      "#ffffff",
      "#bbc4fa",
      "#ffd4eb",
      a,
      "#adbde5",
    ]) +
    grad("light", ["#ffffff34", "#ffffff00"], 0, 1);
  if (size < 64)
    return `<svg xmlns="http://www.w3.org/2000/svg" data-px="${size}" viewBox="0 0 ${size} ${size}" aria-label="${label}"><defs>${defs}</defs>${compact(index, size, g, a, b, c, d)}</svg>`;
  let s = "",
    zip = [109, 48, 0.92],
    name = label,
    font = label.length > 5 ? 19 : label.length > 3 ? 21 : 32,
    tx = 25,
    ty = 123;
  function face(shape) {
    return (
      path(shape, g("side"), 'transform="translate(0 4)"') +
      path(shape, g("body"), 'stroke="' + g("edge") + '" stroke-width="1.4"') +
      `<clipPath id="${id}cut">${path(shape, "white")}</clipPath><g clip-path="url(#${id}cut)">` +
      path("M0 42H162V64Q130 118 0 85Z", g("light")) +
      path("M0 145Q43 134 74 110T160 93V160H0Z", "#fff", 'opacity=".052"') +
      "</g>"
    );
  }
  if (index < 4) {
    let top = [
      "M10 54V39Q10 23 26 23H56Q63 23 69 30L79 40H134Q150 40 150 56V98H10Z",
      "M10 57L20 34Q24 24 35 24H120Q134 24 139 38L150 62V100H10Z",
      "M12 58V44Q12 30 27 30H133Q148 30 148 44V96H12Z",
      "M12 66V52Q12 39 27 39H133Q148 39 148 52V100H12Z",
    ][index];
    if (index === 3)
      s +=
        rect(51, 21, 58, 31, 12, g("side")) +
        rect(60, 29, 40, 21, 6, g("paper"));
    s += path(top, g("side"));
    if (index === 2)
      s +=
        rect(18, 18, 124, 43, 10, g("top")) +
        rect(12, 31, 136, 42, 11, g("side"));
    s +=
      rect(19, 44, 122, 42, 8, g("paper")) +
      rect(14, 50, 132, 40, 10, g("top"));
    let shape = [
      "M9 68Q9 55 23 55H68Q76 55 82 49L87 44Q92 39 101 39H136Q151 39 151 55V118Q151 134 135 134H25Q9 134 9 118Z",
      "M9 66L23 51H136Q151 51 151 66V116L134 134H24Q9 134 9 119Z",
      "M8 62Q8 47 24 47H136Q152 47 152 62V118Q152 134 136 134H24Q8 134 8 118Z",
      "M8 62Q8 47 24 47H136Q152 47 152 62V118Q152 134 136 134H24Q8 134 8 118Z",
    ][index];
    s += face(shape);
    if (index === 3)
      s += rect(23, 63, 49, 13, 5, d) + rect(27, 66, 41, 6, 3, g("paper"));
    if (index === 1)
      s += path("M23 62H62L54 70H15Z M31 74H50L42 82H23Z", "#ffffff44");
    if (index === 2)
      s +=
        rect(18, 57, 55, 6, 3, "#ffffff38") +
        rect(18, 67, 43, 6, 3, "#ffffff38");
    zip = [112, [39, 51, 47, 47][index], 0.98];
  } else if (index < 10) {
    s +=
      rect(17, 19, 126, 86, 15, g("side")) +
      rect(21, 23, 118, 43, 13, g("top")) +
      rect(13, 33, 134, 76, 13, g("side")) +
      rect(17, 37, 126, 55, 11, g("top"));
    s += face(
      "M8 63Q8 48 23 48H137Q152 48 152 63V120Q152 135 137 135H23Q8 135 8 120Z",
    );
    s +=
      index === 4
        ? rect(21, 61, 49, 19, 5, "#15112248") +
          rect(27, 67, 37, 6, 3, g("paper"))
        : mark(index - 4, 24, 61, 1, "#ffffffda");
    zip = [112, 48, 0.94];
    tx = 19;
    ty = 122;
    if (index > 4) font = 18;
  } else if (index < 15) {
    let shape =
      "M28 30Q28 13 45 13H93L132 52V129Q132 145 116 145H44Q28 145 28 129Z";
    s +=
      face(shape) +
      path(
        "M92 14V41Q92 55 106 55H132Z",
        d,
        'opacity=".38" transform="translate(0 3)"',
      ) +
      path("M92 13V38Q92 52 106 52H132Z", g("paper"));
    if (!mini) s += mark(index - 9, 92, 66, 0.86, "#ffffffa0");
    zip = [62, 13, 1.04];
    tx = 80;
    ty = 130;
    font = 33;
  } else if (index < 19) {
    if (index === 16) {
      s +=
        rect(26, 18, 108, 99, 18, g("side")) +
        rect(26, 14, 108, 98, 18, g("disc")) +
        rect(36, 24, 88, 47, 10, "#ffffff68") +
        rect(47, 46, 66, 10, 5, d) +
        circle(109, 51, 3, "#abfff0");
    } else if (index === 17) {
      s +=
        rect(30, 12, 100, 104, 15, g("side")) +
        rect(30, 10, 100, 102, 15, g("disc")) +
        circle(80, 52, 36, g("side")) +
        circle(80, 52, 33, g("disc")) +
        circle(80, 52, 11, d) +
        circle(80, 52, 7, a) +
        path("M105 86L78 53L82 49L125 78Z", g("paper"));
    } else if (index === 18) {
      s +=
        path("M26 42Q26 32 36 30L121 11Q134 8 134 22V108H26Z", g("side")) +
        path("M26 38Q26 28 36 26L121 7Q134 4 134 18V104H26Z", g("top")) +
        path(
          "M44 37L73 31V51H44Z M78 30L114 23V51H78Z M44 56H73V76L44 71Z M78 56H114V82L78 77Z",
          "#ffffffec",
        );
    } else
      s +=
        circle(80, 71, 58, g("side")) +
        circle(80, 68, 58, g("disc")) +
        circle(80, 68, 53, "#ffffff48") +
        circle(80, 68, 51, g("disc")) +
        path(
          "M80 68L44 23Q56 13 69 12Z M80 68L122 29Q131 39 135 53Z",
          "#fff",
          'opacity=".48"',
        ) +
        circle(80, 68, 20, "#34456061") +
        circle(80, 68, 17, g("paper")) +
        circle(80, 68, 11, d) +
        circle(80, 68, 8, b);
    s += face(
      "M9 94Q9 80 24 80H136Q151 80 151 94V124Q151 139 136 139H24Q9 139 9 124Z",
    );
    zip = [116, 80, 0.72];
    tx = 21;
    ty = 121;
    font = 29;
  } else {
    s +=
      rect(25, 22, 113, 113, 24, g("side")) +
      face(
        "M18 44Q18 19 43 19H117Q142 19 142 44V116Q142 141 117 141H43Q18 141 18 116Z",
      );
    s += path(
      "M42 45Q42 39 48 42L76 59Q82 63 76 67L48 84Q42 87 42 81Z",
      g("gold"),
    );
    zip = [107, 19, 0.96];
    tx = 38;
  }
  const sheet = index >= 10 && index < 15;
  const image = index >= 15 && index < 19;
  if (mini) {
    if (index > 4 && index < 10) {
      name = label.slice(4);
      font = 35;
      ty = 122;
    } else font += 4;
  }
  const x = sheet ? 58 : image ? 122 : index === 19 ? 111 : 120;
  const h = sheet ? 87 : image ? 139 : index === 19 ? 89 : 134;
  const scale = mini ? (sheet ? 1.26 : image ? 1 : 1.12) : zip[2];
  s += clasp(x, zip[1], scale, g, mini, h);

  s += `<text x="${tx}" y="${ty}" text-anchor="${index >= 10 && index < 15 ? "middle" : "start"}" fill="white" font-family="Segoe UI Variable Display,Segoe UI,Arial" font-size="${font}" font-weight="750" letter-spacing="-.7">${name}</text>`;
  return `<svg xmlns="http://www.w3.org/2000/svg" data-px="${size}" viewBox="0 0 160 160" role="img" aria-label="${label}"><defs>${defs}</defs>${s}</svg>`;
}
module.exports = { icon, groups };
