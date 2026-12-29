'use strict';

// Without JavaScript each launcher screenshot is a normal, full-size image link.
const switcher = document.querySelector('.switch');
const choices = switcher.querySelectorAll('button');

function selectScreen(selected) {
  for (const button of choices) {
    const active = selected === button;
    button.setAttribute('aria-pressed', String(active));
    document.getElementById(button.getAttribute('aria-controls')).hidden = !active;
  }
}
for (const button of choices) {
  button.addEventListener('click', () => selectScreen(button));
}
selectScreen(choices[0]);
switcher.hidden = false;

const dialog = document.querySelector('dialog');
if (typeof dialog.showModal === 'function') {
  const images = Array.from(document.querySelectorAll('.zoom'));
  const picture = dialog.querySelector('#large');
  const caption = dialog.querySelector('.caption p');
  let position = 0;

  function show(index) {
    position = (index + images.length) % images.length;
    const source = images[position];
    picture.src = source.href;
    picture.alt = source.querySelector('img').alt;
    caption.textContent = (position + 1) + ' / ' + images.length + '   ·   ' + source.dataset.caption;
  }

  images.forEach((source, i) => {
    source.addEventListener('click', event => {
      if (event.ctrlKey || event.shiftKey || event.metaKey || event.altKey || event.button !== 0) return;
      event.preventDefault();
      show(i);
      dialog.showModal();
    });
  });
  dialog.querySelector('.close').addEventListener('click', () => dialog.close());
  dialog.querySelector('.prev').addEventListener('click', () => show(position - 1));
  dialog.querySelector('.next').addEventListener('click', () => show(position + 1));
  dialog.addEventListener('keydown', event => {
    if (event.key === 'ArrowRight' || event.key === 'ArrowLeft') {
      event.preventDefault();
      show(position + (event.key === 'ArrowRight' ? 1 : -1));
    }
  });
  dialog.addEventListener('click', event => {
    if (event.target === dialog) dialog.close();
  });
}
