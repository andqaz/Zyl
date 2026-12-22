/* Карточки скорости и окно сравнения используют выборку из benchmarks.js. */
function fileCount(n, lang) {
  return speedCopy[lang].files.replace(/[0-9][0-9 ,.  ]*[0-9]/, () =>
    n.toLocaleString(lang, {useGrouping:true}));
}

function benchmarkContext(os, lang) {
  const hosts = {
    Windows: 'Windows 11 · Core Ultra 9 285K',
    macOS: 'macOS 27.3 · M1 Pro',
    Ubuntu: 'Ubuntu 26.04 · VMware · 8 vCPU'
  };
  return hosts[os]+' · '+fileCount(190,lang)+' · '+medians[lang];
}

function archiveSize(sample, i, lang) {
  const line = document.createElement('small');
  line.className = 'zyl-stats';
  const size = (sample.bytes[i]/1e6).toLocaleString(lang,{maximumFractionDigits:2});
  line.textContent = zylSpeedCopy[lang].archive+' '+size+' MB';
  return line;
}

const speed = (() => {
  const id = name => document.getElementById(name);
  const dialog = id('measurements');
  const tasks = ['extract', 'create'];
  const buttons = [...id('speed-tasks').children];
  const formats = id('speed-formats');
  const codecs = ['ZYL','ZIP','7z'];
  const requested = new URLSearchParams(location.search).get('format')?.toLowerCase();
  let codec = codecs.find(name => name.toLowerCase() === requested) || 'ZYL';
  let mac, linux;
  let selected;
  let index = 0;
  let language;

  /** Синхронизирует выбор платформы и формата с таблицей измерений. */
  function update(lang, useMac = mac, useLinux = linux) {
    mac = useMac;
    linux = useLinux;
    language = lang;
    const os = linux ? 'Ubuntu' : mac ? 'macOS' : 'Windows';
    const task = tasks[index];
    selected = siteBenchmarks.find(row => row.os === os && row.codec === codec && row.task === task);
    const copy = speedCopy[lang];
    const seconds = value => value.toLocaleString(lang, {
      minimumFractionDigits: 3, maximumFractionDigits: 5
    })+' '+flightCopy[lang].seconds;
    const actions = [copy.unzip,copy.zip].map(label => label.replace('ZIP',codec));
    id('speed-format').textContent = selected.format;
    id('speed-files').textContent = fileCount(190,lang);
    id('speed-time').textContent = copy.time.replace('@',seconds(selected.times[0]));
    id('speed-claim').textContent = actions[index]+' · '+archiveSize(selected,0,lang).textContent;
    id('speed-legend').textContent = copy.legend;
    id('speed-conditions').textContent = benchmarkContext(os,lang);
    id('show-tests').textContent = copy.more;
    id('close-tests').setAttribute('aria-label',copy.close);
    [...formats.children].forEach((button,i) => button.setAttribute('aria-pressed',String(codecs[i] === codec)));
    buttons.forEach((button,i) => {
      button.hidden = i >= actions.length;
      button.textContent = actions[i] || '';
      button.setAttribute('aria-pressed',String(i === index));
    });
    const {times,tools} = selected;
    const longest = Math.max(...times);
    const chart = id('speed-bars');
    chart.replaceChildren(...tools.map((name, i) => {
      const row = document.createElement('li');
      const value = document.createElement('strong');
      value.textContent = seconds(times[i]);
      const bar = document.createElement('div');
      bar.style.setProperty('--duration', times[i] / longest * 100 + '%');
      row.append(name, value, bar);
      if (tools.length === 2) row.append(archiveSize(selected,i,lang));
      return row;
    }));
  }

  [...formats.children].forEach((button, i) => {
    button.onclick = () => {
      codec = codecs[i];
      index = 0;
      update(language);
    };
  });
  buttons.forEach((button, i) => {
    button.onclick = () => {
      index = i;
      update(language);
    };
  });
  id('show-tests').onclick = () => {
    const field = id('benchmark-case');
    field.selectedIndex = siteBenchmarks.indexOf(selected) + 1;
    field.dispatchEvent(new Event('change'));
    dialog.showModal();
  };
  id('close-tests').onclick = () => dialog.close();
  return {update};
})();
