// Регистрирует компоненты и синхронизирует палитру справки с системной темой.
import { setTheme } from "@fluentui/web-components";
import { webDarkTheme, webLightTheme } from "@fluentui/tokens";
import "@fluentui/web-components/button.js";
import "@fluentui/web-components/anchor-button.js";
import "@fluentui/web-components/badge.js";
import "@fluentui/web-components/divider.js";
import "@fluentui/web-components/text-input.js";
import "@fluentui/web-components/option.js";
import "@fluentui/web-components/listbox.js";
import "@fluentui/web-components/dropdown.js";
import "@fluentui/web-components/message-bar.js";

const dark = matchMedia("(prefers-color-scheme: dark)");
const syncTheme = () => setTheme(dark.matches ? webDarkTheme : webLightTheme);
dark.addEventListener("change", syncTheme);
syncTheme();

const icons = FLUENT_ICONS;
/// Создаёт значок из встроенных SVG без загрузки внешних ресурсов.
window.guideIcon = (id, slot) => {
  const svg = new DOMParser().parseFromString(
    icons[id],
    "image/svg+xml",
  ).documentElement;
  svg.setAttribute("aria-hidden", "true");
  if (slot) svg.setAttribute("slot", slot);
  return document.importNode(svg, true);
};
