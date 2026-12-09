/* Замеры для страницы скачивания. Каждая строка ссылается на отдельную
 * опубликованную серию. Время участников указано в секундах. */
const siteBenchmarks = [
  {format:'TAR.BZ2', task:'create', zyl:3.449, other:4.871, report:'tar-bz2-block-order.md'},
  {format:'TAR.BZ2', task:'extract', zyl:2.101, other:2.603, report:'tar-bz2-block-order.md'},
  {format:'TAR.ZST', task:'extract', zyl:0.570, other:0.949, report:'tar-zst-extract-memory.md'},
  {format:'TAR.GZ', task:'extract', zyl:0.587, other:0.943, extra:[['bsdtar',0.614],['explorer',0.867]], report:'tar-gz-mixed.md'},
  {format:'TAR.LZ4', task:'create', zyl:0.734, other:4.491, tool:'7-Zip + lz4', extra:[['tar.exe + lz4',1.033]], report:'tar-lz4-size-speed.md'},
  {format:'RAR', task:'extract', zyl:0.895, other:1.153, report:'rar-extract-memory.md'},
  {format:'RAR solid', task:'extract', zyl:0.907, other:1.153, report:'rar-extract-memory.md'},
  {format:'CAB MSZIP', task:'extract', zyl:0.562, other:0.815, report:'cab-extract-memory.md'},
  {format:'CAB LZX', task:'extract', zyl:0.585, other:0.847, report:'cab-extract-memory.md'},
  {format:'ISO / UDF', task:'extract', zyl:24.623, other:35.874, input:'isoInput', report:'disk_image/windows10-udf.md'},
  {format:'DMG · UDRO', task:'create', zyl:2.078, other:32.952, tool:'hdiutil create', os:'macOS ARM64', report:'disk_image/macos-dmg.md'},
  {format:'ZIP · Zyl 1.0.3', task:'create', zyl:2.06, other:4.27, extra:[['explorer',7.31]], input:'zipInput', report:'zip-windows-103.json'}
];

/** Обновляет таблицу и коэффициент из одного замера, сохраняя выбор при смене языка. */
function updateBenchmark(lang, copy) {
  const field = document.getElementById('benchmark-case');
  const index = Math.max(0, field.selectedIndex);
  field.setAttribute('aria-label', copy.selectTest);
  if (field.lang !== lang) {
    field.replaceChildren(...siteBenchmarks.map(item => new Option(item.format+' · '+copy[item.task])));
    field.selectedIndex = index;
    field.lang = lang;
  }

  const sample = siteBenchmarks[index];
  const competitor = sample.tool || '7-Zip 26.06';
  const format = (value, digits) => value.toLocaleString(lang, {maximumFractionDigits:digits});
  document.getElementById('ratio').textContent = format(sample.other / sample.zyl, 2);
  const summary = {en:'Zyl speedup over '+competitor, ru:'Ускорение Zyl относительно '+competitor,
    kk:competitor+' бағдарламасымен салыстырғандағы Zyl жылдамдығы'};
  document.getElementById('benchmark-summary').textContent = summary[lang];
  document.getElementById('benchmark-context').textContent = (sample.os || 'Windows x64')+' · '+copy[sample.input || 'mixed'];
  document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v1.2.0/bench/'+sample.report;

  const rows = [['Zyl',sample.zyl],[competitor,sample.other],...(sample.extra || [])];
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds]) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool === 'explorer' ? copy.explorer : tool;
    const time = document.createElement('td');
    time.textContent = format(seconds,3)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}
