// The plugin page's list, from plugins.json: the newest version of each
// engine plugin for each system, which the web server reads live from the
// GitLab package registry (see deploy/nginx/):
//   {"plugins": [{"id", "version", "platform", "api", "url", "sha256", "size"}, ...]}
(function () {
  function el(tag, className, text) {
    var node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  }

  function label(parent, tag, className, key, text) {
    var node = parent.appendChild(el(tag, className, text));
    node.setAttribute('data-i18n', key);
    return node;
  }

  // Glimpse's own engines, in its order; any other plugin follows by its id.
  var KNOWN = {
    'ocr-paddle': {order: 1, name: 'PaddleOCR', kind: 'ocr',
      desc: 'The most accurate, especially for Chinese and Japanese; one model reads every supported language (about 31 MB, downloaded when first used).'},
    'ocr-tesseract': {order: 2, name: 'Tesseract', kind: 'ocr',
      desc: 'The classic open-source engine; a model of 2-4 MB per language, downloaded when first used.'},
    'translate-firefox': {order: 3, name: 'Firefox translation', kind: 'translate', localName: true,
      desc: "Firefox's offline translation engine: a small model of 35-70 MB per language direction, fast on any computer."},
    'translate-llama': {order: 4, name: 'Local model (llama.cpp)', kind: 'translate', localName: true,
      desc: 'Runs language models on this computer (llama.cpp), on the graphics card when there is one; models of 1-6 GB, downloaded when first used, or a GGUF model file of your own.'}
  };
  var KINDS = {ocr: 'Text recognition', translate: 'Translation', other: 'Engine'};
  var PLATFORMS = [
    {id: 'windows-x64', key: 'pl.windows', text: 'Windows x64'},
    {id: 'linux-x64', key: 'pl.linux', text: 'Linux x86-64'}
  ];

  function size(bytes) {
    if (!bytes) return '';
    return bytes >= 1048576 ? (bytes / 1048576).toFixed(1) + ' MB' : Math.max(1, Math.round(bytes / 1024)) + ' KB';
  }

  // The visitor's system, as far as the browser tells.
  function visitorPlatform() {
    var ua = navigator.userAgent || '';
    var platform = (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || '';
    if (/linux/i.test(platform + ' ' + ua) && !/android/i.test(ua) && !/windows/i.test(ua)) return 'linux-x64';
    return 'windows-x64';
  }

  function status(key, text) {
    var line = document.getElementById('plugin-status');
    line.setAttribute('data-i18n', key);
    line.textContent = text;
    delete line.dataset.en;
    line.hidden = !key;
    if (window.glimpseRetranslate) window.glimpseRetranslate();
  }

  function card(id, files) {
    var known = KNOWN[id] || {name: id, kind: id.indexOf('ocr-') === 0 ? 'ocr' : id.indexOf('translate-') === 0 ? 'translate' : 'other'};
    var box = el('article', 'release plugin');
    var head = box.appendChild(el('div', 'release-head'));
    var title = head.appendChild(el('h3'));
    var name = title.appendChild(el('span', '', known.name));
    if (known.localName) name.setAttribute('data-i18n', 'pl.name.' + id);
    label(title, 'span', 'badge', 'pl.kind.' + known.kind, KINDS[known.kind]);
    head.appendChild(el('span', 'release-date', id));

    // A button per system, the visitor's first and primary.
    var group = head.appendChild(el('div', 'dl-group plugin-downloads'));
    var mine = visitorPlatform();
    var platforms = PLATFORMS.slice().sort(function (a, b) { return (b.id === mine) - (a.id === mine); });
    platforms.forEach(function (platform) {
      var file = files[platform.id];
      if (!file) return;
      var button = group.appendChild(el('a', 'btn' + (platform.id === mine ? ' primary' : '')));
      label(button, 'span', '', platform.key, platform.text);
      button.href = file.url;
      button.setAttribute('download', file.url.split('/').pop());
      button.title = file.url.split('/').pop();
    });

    var notes = box.appendChild(el('div', 'notes'));
    if (known.desc) label(notes, 'p', 'notes-text', 'pl.desc.' + id, known.desc);
    var list = notes.appendChild(el('ul', 'plugin-files'));
    PLATFORMS.forEach(function (platform) {
      var file = files[platform.id];
      if (!file) return;
      var item = list.appendChild(el('li'));
      label(item, 'strong', '', platform.key, platform.text);
      item.appendChild(document.createTextNode(': '));
      label(item, 'span', '', 'pl.version', 'Version');
      item.appendChild(document.createTextNode(' ' + file.version + ' · '));
      label(item, 'span', '', 'pl.api', 'Interface');
      item.appendChild(document.createTextNode(' ' + file.api + ' · ' + size(file.size) + ' · '));
      label(item, 'span', '', 'pl.sha', 'SHA-256');
      item.appendChild(document.createTextNode(' '));
      item.appendChild(el('code', 'sha', file.sha256 || ''));
    });
    return box;
  }

  function show(plugins) {
    var byId = {};
    plugins.forEach(function (p) {
      if (!p.id || !p.url) return;
      byId[p.id] = byId[p.id] || {};
      byId[p.id][p.platform] = p;
    });
    var ids = Object.keys(byId).sort(function (a, b) {
      var oa = (KNOWN[a] || {}).order || 99, ob = (KNOWN[b] || {}).order || 99;
      return oa !== ob ? oa - ob : (a < b ? -1 : a > b ? 1 : 0);
    });
    if (!ids.length) {
      status('pl.none', 'No plugins yet.');
      return;
    }
    var listBox = document.getElementById('plugin-list');
    ids.forEach(function (id) { listBox.appendChild(card(id, byId[id])); });
    status('', '');
  }

  // Read live from GitLab by the server on every visit (cached for a minute).
  fetch('plugins.json', {cache: 'no-cache'})
    .then(function (response) {
      if (!response.ok) throw new Error(response.status);
      return response.json();
    })
    .then(function (data) { show((data && data.plugins) || []); })
    .catch(function () { status('pl.error', 'The plugins cannot be read right now. Try again later.'); });
})();
