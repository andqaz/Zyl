/* Определяет подходящий пакет для страницы загрузки по данным браузера.
   Если архитектура скрыта, оставляет выбор пользователю. */
async function detectDownload(navigatorInfo) {
  const hints = navigatorInfo.userAgentData;
  const platform = hints?.platform || navigatorInfo.platform || '';
  const agent = navigatorInfo.userAgent || '';
  if (hints?.mobile || /Android|iPhone|iPad|CrOS/i.test(agent) ||
      (/Mac/i.test(platform) && navigatorInfo.maxTouchPoints > 1)) return null;
  const windows = /Win/i.test(platform);

  const mac = /Mac/i.test(platform);
  if (!windows && !mac && !/Linux/i.test(platform)) return null;
  let architecture;
  try {
    const info = await hints?.getHighEntropyValues?.(windows ? ['architecture', 'bitness'] : ['architecture']);
    if (windows && info?.bitness === '32') return null;
    architecture = info?.architecture;
  } catch (error) {
    console.debug('Architecture hint unavailable', error);
  }
  // На Apple Silicon строка совместимости тоже может содержать Intel Mac OS X.
  const signature = architecture || (mac ? platform : platform + ' ' + agent);
  if (windows) {
    if (/arm64|aarch64|^arm$/i.test(signature)) return 'Windows-Setup-arm64.exe';
    if (/x64|x86_64|amd64|^x86$|WOW64/i.test(signature)) return 'Windows-Setup-x64.exe';
    return null;
  }
  if (/arm64|aarch64|^arm$/i.test(signature)) return mac ? 'macOS-arm64.dmg' : 'linux-arm64.deb';
  if (/x86_64|amd64|^x86$/i.test(signature)) return mac ? 'macOS-amd64.dmg' : 'linux-amd64.deb';
  return null;
}
