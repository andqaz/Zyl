// Локальная навигация и полнотекстовый поиск по статьям открытого языка.
// Содержимое доступно без сети, без скриптов все разделы читаются подряд.
"use strict";
const articles = [...document.querySelectorAll("article")];
const menu = [...document.querySelectorAll("nav a")];
const input = document.querySelector("fluent-text-input");
const results = document.querySelector("#results");
const matches = results.querySelector("div");
const language = document.querySelector("fluent-dropdown");
const title = document.title;

const icons = [
  "book_open",
  "folder",
  "folder_zip",
  "arrow_download",
  "document_search",
  "lock_closed",
  "edit",
  "archive",
  "hard_drive",
  "shield_checkmark",
  "settings",
  "keyboard",
  "arrow_download",
];
menu.forEach((link, i) => link.prepend(guideIcon(link.dataset.icon || icons[i])));
language.parentElement.prepend(guideIcon("globe"));
input.prepend(guideIcon("search", "start"));
for (const meta of document.querySelectorAll("small"))
  meta.prepend(guideIcon("desktop"));
for (const link of document.querySelectorAll("footer a"))
  link.append(guideIcon("arrow_right"));
for (const caption of document.querySelectorAll(
  "figcaption fluent-anchor-button",
))
  caption.append(guideIcon("open", "end"));
const topLink = document.querySelector("#top");
const up = document.createElement("fluent-button");
up.setAttribute("appearance", "subtle");
up.append(guideIcon("arrow_up", "start"), topLink.textContent);
up.addEventListener("click", () => window.scrollTo(0, 0));
topLink.replaceWith(up);

/// Показывает статью по адресу и синхронизирует навигацию.
function showTopic() {
  const topic =
    articles.find((a) => "#" + a.id === location.hash) || articles[0];
  input.value = "";
  results.hidden = true;
  for (const article of articles) article.hidden = article !== topic;
  for (const link of menu) {
    if (link.hash === "#" + topic.id) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  document.title = topic.querySelector("h1").textContent + " · " + title;
  window.scrollTo(0, 0);
  if (menu[0].parentElement.scrollWidth > menu[0].parentElement.clientWidth)
    menu
      .find((a) => a.hasAttribute("aria-current"))
      .scrollIntoView({ block: "nearest", inline: "center" });
}

/// Ищет все слова в пределах статьи и показывает фрагмент совпадения.
function search() {
  const terms = input.value.trim().toLowerCase().split(/\s+/);
  if (!terms[0]) return showTopic();
  matches.replaceChildren();
  results.hidden = false;
  for (const article of articles) {
    article.hidden = true;
    const blocks = [...article.querySelectorAll("h1,h2,p,dl div,li,pre")].map(
      (node) => node.textContent,
    );
    const text = blocks.join(" ").toLowerCase();
    if (!terms.every((word) => text.includes(word))) continue;
    const link = document.createElement("a");
    link.href = "#" + article.id;
    link.textContent = blocks[0];
    const excerpt = document.createElement("span");
    excerpt.textContent =
      blocks
        .slice(1)
        .find((line) =>
          terms.some((word) => line.toLowerCase().includes(word)),
        ) || blocks[1];
    link.append(excerpt, guideIcon("arrow_right"));
    matches.append(link);
  }
  results.querySelector("p").hidden = matches.childElementCount > 0;
  window.scrollTo(0, 0);
}

language.addEventListener("change", () => {
  const file = language.selectedOptions[0]?.value;
  if (file && file !== document.documentElement.lang + ".html")
    location.href = file + location.hash;
});
input.addEventListener("input", search);
window.addEventListener("hashchange", showTopic);
document.addEventListener("click", (event) => {
  const link = event.target.closest('a[href^="#"]');
  if (link && link.hash === location.hash) showTopic();
});
document.addEventListener("keydown", (event) => {
  if (event.key === "Escape" && input.value) showTopic();
  if (event.key === "/" && document.activeElement !== input) {
    event.preventDefault();
    input.focus();
  }
});
showTopic();
