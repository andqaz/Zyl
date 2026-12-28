/* Замеры ядра 2.1.0 на 2 000 файлах. В исходных данных время указано в мс.
 * Диаграмма и подробные таблицы используют одну и ту же медиану. */
const medians = {"en": "Median of 3 runs", "ru": "Медиана 3 запусков", "kk": "3 өлшемнің медианасы", "de": "Median aus 3 Durchläufen", "es": "Mediana de 3 pruebas", "fr": "Médiane de 3 essais", "it": "Mediana di 3 prove", "pt": "Mediana de 3 testes", "zh": "3 次测试的中位数", "ja": "3 回の中央値", "ko": "3회 측정 중앙값"};
const benchmarkReport = 'https://github.com/andqaz/Zyl/blob/main/bench/shared-210/README.md';
// Размеры контрольных файлов общие для всех систем. В bytes хранятся результаты создания.
const referenceSizes = {ZIP: 33728521, '7z': 33158341};
const measurements = [
  {"os": "Windows", "codec": "ZIP", "tools": ["Zyl 2.1.0", "7-Zip 26.06", "Windows tar"], "pack": [72.192, 178.133, 863.722], "extract": [554.251, 960.156, 677.157], "bytes": [33793653, 33807206, 33886977]},
  {"os": "Windows", "codec": "7z", "tools": ["Zyl 2.1.0", "7-Zip 26.06"], "pack": [729.436, 1161.798], "extract": [539.933, 950.587], "bytes": [33279325, 33158343]},
  {"os": "macOS", "codec": "ZIP", "tools": ["Zyl 2.1.0", "7-Zip 26.06", "ditto"], "pack": [49.956, 290.96, 782.654], "extract": [123.539, 264.618, 534.349], "bytes": [33793653, 33807206, 33821561]},
  {"os": "macOS", "codec": "7z", "tools": ["Zyl 2.1.0", "7-Zip 26.06"], "pack": [481.599, 2048.339], "extract": [124.266, 270.247], "bytes": [33279462, 33158381]},
  {"os": "Ubuntu", "codec": "ZIP", "tools": ["Zyl 2.1.0", "7-Zip 26.06", "Info-ZIP"], "pack": [96.397, 1519.092, 1018.672], "extract": [68.167, 305.197, 470.965], "bytes": [33793653, 33807206, 33832956]},
  {"os": "Ubuntu", "codec": "7z", "tools": ["Zyl 2.1.0", "7-Zip 26.06"], "pack": [1966.556, 1947.721], "extract": [225.286, 457.409], "bytes": [33279741, 33159757]}
];
const siteBenchmarks = measurements.flatMap(row => ['create','extract'].map(task => {
  const times = (task === 'create' ? row.pack : row.extract).map(ms => ms / 1000);
  const referenceBytes = task === 'extract' ? referenceSizes[row.codec] : undefined;
  return {...row, task, referenceBytes, format: row.os+' · '+row.codec, times};
}));

/** Обновляет таблицу и коэффициент из одного замера, сохраняя выбор при смене языка. */
function updateBenchmark(lang, copy) {
  const field = document.getElementById('benchmark-case');
  const index = field.selectedIndex < 0 ? 0 : field.selectedIndex;
  field.setAttribute('aria-label', copy.selectTest);
  if (field.lang !== lang) {
    field.replaceChildren(new Option(copy.overview), ...siteBenchmarks.map(item =>
      new Option(item.format+' · '+copy[item.task])));
    field.selectedIndex = index;
    field.lang = lang;
  }

  const overview = index === 0;
  document.getElementById('speed-overview').hidden = !overview;
  document.getElementById('speed-detail').hidden = overview;
  document.querySelector('#speed-detail [data-copy="elapsed"]').textContent = copy.elapsed;
  if (overview) {
    const rows = siteBenchmarks.filter(sample => sample.os === 'Windows' && sample.codec === 'ZIP').map(sample => {
      const row = document.createElement('tr');
      const operation = document.createElement('th');
      operation.scope = 'row';
      operation.textContent = copy[sample.task]+' · '+sample.format;
      row.append(operation);
      const times = sample.times;
      const max = Math.max(...times.filter(Number.isFinite));
      for (const seconds of times) {
        const cell = row.insertCell();
        cell.textContent = seconds == null ? '—' : seconds.toLocaleString(lang,{minimumFractionDigits:3,maximumFractionDigits:3});
        if (seconds != null) cell.style.setProperty('--time', (100*seconds/max)+'%');
      }
      return row;
    });
    document.getElementById('overview-rows').replaceChildren(...rows);
    document.getElementById('overview-context').textContent =
      benchmarkContext('Windows',lang)+' · '+copy.seconds;
    document.getElementById('benchmark-report').href = benchmarkReport;
    return;
  }
  const sample = siteBenchmarks[index-1];
  const format = (value, digits) => value.toLocaleString(lang, {maximumFractionDigits:digits});
  const ratio = document.getElementById('ratio');
  const peer = sample.tools.length - 1;
  ratio.parentElement.hidden = peer === 0;
  ratio.textContent = peer ? format(sample.times[peer] / sample.times[0], 2) : '';
  const title = peer ? sample.tools[peer]+' / '+sample.tools[0] : sample.tools[0];
  document.getElementById('benchmark-summary').textContent = title+' · '+copy[sample.task];
  document.getElementById('benchmark-context').textContent = benchmarkContext(sample.os,lang);
  document.getElementById('benchmark-report').href = benchmarkReport;
  const rows = sample.tools.map((tool,i) => [tool,sample.times[i]]);
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds], i) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool;
    name.append(archiveSize(sample, i, lang));
    const time = document.createElement('td');
    time.textContent = format(seconds,5)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}
