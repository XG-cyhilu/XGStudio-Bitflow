(function () {
  'use strict';

  var api = window.Bitflow;

  var state = {
    theme: 'light',
    settings: null,
    sessions: [],          // { id, term, fit, pane, shell, decoder, title, alive }
    activeId: 0
  };

  var el = {
    sessionList: document.getElementById('session-list'),
    newBtn: document.getElementById('btn-new'),
    emptyNew: document.getElementById('btn-empty-new'),
    shellMenu: document.getElementById('shell-menu'),
    title: document.getElementById('session-title'),
    sub: document.getElementById('session-sub'),
    termWrap: document.querySelector('.term-wrap'),
    empty: document.getElementById('term-empty'),
    engineDot: document.getElementById('engine-dot'),
    engineLabel: document.getElementById('engine-label'),
    statShell: document.getElementById('stat-shell'),
    statSize: document.getElementById('stat-size'),
    statPid: document.getElementById('stat-pid'),
    clearBtn: document.getElementById('btn-clear'),
    cmdBtn: document.getElementById('btn-cmd'),
    settingsBtn: document.getElementById('btn-settings'),
    toast: document.getElementById('toast')
  };

  var toastTimer = 0;

  function fatal(text) {
    var sub = document.querySelector('.empty-sub');
    var title = document.querySelector('.empty-title');
    if (title) title.textContent = '会话启动失败';
    if (sub) sub.textContent = text;
    el.empty.hidden = false;
  }

  window.addEventListener('error', function (ev) {
    fatal('脚本错误：' + (ev.message || 'unknown'));
  });

  function toast(text) {
    el.toast.textContent = text;
    el.toast.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(function () { el.toast.hidden = true; }, 2600);
  }

  // 剪贴板走宿主 Win32，不依赖 WebView2 的异步权限（自造 origin 下会被拒）
  function copyText(text) {
    api.call('clip.set', { text: text }).then(function (res) {
      if (res && res.ok) toast('已复制 ' + text.length + ' 个字符');
    }).catch(function () { toast('复制失败'); });
  }

  function pasteFromClipboard(s) {
    api.call('clip.get', {}).then(function (res) {
      var text = (res && res.text) || '';
      if (!text) return;
      s.term.paste(text);
    }).catch(function () { toast('粘贴失败'); });
  }

  function themeColors() {
    var dark = state.theme === 'dark';
    return {
      background: dark ? '#1f1f1f' : '#ffffff',
      foreground: dark ? '#e6e6e6' : '#242424',
      cursor: dark ? '#4cc2ff' : '#0f6cbd',
      cursorAccent: dark ? '#1f1f1f' : '#ffffff',
      selectionBackground: dark ? 'rgba(76,194,255,0.28)' : 'rgba(15,108,189,0.20)',
      black: dark ? '#1f1f1f' : '#242424',
      red: dark ? '#ff8080' : '#b10e1c',
      green: dark ? '#54b054' : '#0e700e',
      yellow: dark ? '#e0c94a' : '#7a6a00',
      blue: dark ? '#479ef5' : '#0f6cbd',
      magenta: dark ? '#c586c0' : '#7a3e9d',
      cyan: dark ? '#4ec9b0' : '#0f6f74',
      white: dark ? '#e6e6e6' : '#242424',
      brightBlack: dark ? '#8a8a8a' : '#616161'
    };
  }

  function termOptions() {
    var s = state.settings || {};
    return {
      fontFamily: s.fontFamily || 'Cascadia Mono',
      fontSize: s.fontSize || 14,
      scrollback: s.scrollback || 8000,
      cursorStyle: s.cursorStyle || 'bar',
      cursorBlink: true,
      allowTransparency: false,
      convertEol: false,
      theme: themeColors(),
      windowsPty: { backend: 'conpty' }
    };
  }

  function active() {
    for (var i = 0; i < state.sessions.length; i++) {
      if (state.sessions[i].id === state.activeId) return state.sessions[i];
    }
    return null;
  }

  function b64ToBytes(b64) {
    var bin = atob(b64);
    var out = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }

  function shellLabel(shell) {
    if (shell === 'pwsh') return 'PowerShell 7';
    if (shell === 'powershell') return 'Windows PowerShell';
    if (shell === 'cmd') return '命令提示符';
    if (shell === 'wsl') return 'WSL';
    return 'Shell';
  }

  function renderRail() {
    el.sessionList.textContent = '';
    state.sessions.forEach(function (s) {
      var item = document.createElement('div');
      item.className = 'session-item' + (s.id === state.activeId ? ' is-active' : '') + (s.alive ? '' : ' s-dead');

      var icon = document.createElement('span');
      icon.className = 's-icon';
      icon.innerHTML = '<svg viewBox="0 0 20 20" fill="none"><rect x="2.6" y="4.2" width="14.8" height="11.6" rx="1.6" stroke="currentColor" stroke-width="1.2"/><path d="m6 8.4 1.9 1.7L6 11.8M9.6 11.9h3.4" stroke="currentColor" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/></svg>';

      var name = document.createElement('span');
      name.className = 's-name';
      name.textContent = s.title;

      var close = document.createElement('span');
      close.className = 's-close';
      close.innerHTML = '<svg viewBox="0 0 16 16" fill="none"><path d="m5 5 6 6m0-6-6 6" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"/></svg>';
      close.addEventListener('click', function (ev) {
        ev.stopPropagation();
        closeSession(s.id);
      });

      item.addEventListener('click', function () { activate(s.id); });
      item.appendChild(icon);
      item.appendChild(name);
      item.appendChild(close);
      el.sessionList.appendChild(item);
    });

    el.empty.hidden = state.sessions.length > 0;
    el.engineLabel.textContent = state.sessions.length ? state.sessions.length + ' 个会话' : '就绪';
    el.engineDot.classList.toggle('is-off', state.sessions.length === 0);
  }

  function activate(id) {
    state.activeId = id;
    var s = active();
    state.sessions.forEach(function (x) {
      x.pane.style.display = x.id === id ? 'block' : 'none';
    });
    if (s) {
      setTimeout(function () {
        try {
          s.fit.fit();
          sendResize(s);
        } catch (e) { /* 尺寸还没稳定 */ }
        s.term.focus();
        el.title.textContent = s.title;
        el.sub.textContent = 'ConPTY · ' + shellLabel(s.shell);
        el.statShell.textContent = shellLabel(s.shell);
        el.statSize.textContent = s.term.cols + ' × ' + s.term.rows;
        el.statPid.textContent = 'pid ' + (s.pid || '—');
      }, 30);
    } else {
      el.title.textContent = '终端';
      el.sub.textContent = 'ConPTY · 本地 shell';
      el.statShell.textContent = '—';
      el.statSize.textContent = '80 × 24';
      el.statPid.textContent = 'pid —';
    }
    renderRail();
  }

  function sendResize(s) {
    api.call('term.resize', { id: s.id, cols: s.term.cols, rows: s.term.rows }).catch(function () {});
  }

  function createSession(shell) {
    var cols = 100, rows = 28;
    var a = active();
    if (a) { cols = a.term.cols; rows = a.term.rows; }

    api.call('term.start', { shell: shell || '', cols: cols, rows: rows }).then(function (data) {
      var info = data.session;
      var pane = document.createElement('div');
      pane.className = 'term-pane';
      pane.style.cssText = 'position:absolute;inset:0;padding:8px 0 2px 16px;display:none;';
      el.termWrap.appendChild(pane);

      var term = new window.Terminal(termOptions());
      var fit = new window.FitAddon.FitAddon();
      term.loadAddon(fit);
      term.open(pane);

      var s = {
        id: info.id,
        term: term,
        fit: fit,
        pane: pane,
        shell: info.shell,
        pid: info.pid,
        alive: true,
        decoder: new TextDecoder('utf-8'),
        title: shellLabel(info.shell) + ' ' + info.id
      };
      state.sessions.push(s);

      term.onData(function (data) {
        api.call('term.input', { id: s.id, data: data }).catch(function (err) {
          if (s.alive) toast(err.message);
        });
      });

      term.onResize(function () {
        el.statSize.textContent = term.cols + ' × ' + term.rows;
        sendResize(s);
      });

      term.attachCustomKeyEventHandler(function (ev) {
        if (ev.type !== 'keydown') return true;
        if (ev.ctrlKey && ev.shiftKey && ev.key.toLowerCase() === 'p') {
          openCmdDialog();
          return false;
        }
        if (ev.ctrlKey && ev.shiftKey && ev.key.toLowerCase() === 't') {
          newSession(state.settings ? state.settings.shell : 'pwsh');
          return false;
        }
        // Ctrl+Shift+C：有选区就复制，没有选区时仍按中断（^C）下发
        if (ev.ctrlKey && ev.shiftKey && ev.key.toLowerCase() === 'c') {
          var sel = term.getSelection();
          if (sel) { copyText(sel); return false; }
          return true;
        }
        // Ctrl+Shift+V：从系统剪贴板粘贴到 PTY（忽略长按产生的重复事件）
        if (ev.ctrlKey && ev.shiftKey && ev.key.toLowerCase() === 'v') {
          if (!ev.repeat) pasteFromClipboard(s);
          return false;
        }
        return true;
      });

      activate(s.id);
    }).catch(function (err) {
      fatal(err.message);
    });
  }

  function closeSession(id) {
    api.call('term.close', { id: id }).catch(function () {});
    var idx = -1;
    state.sessions.forEach(function (s, i) { if (s.id === id) idx = i; });
    if (idx < 0) return;
    var s = state.sessions[idx];
    try { s.term.dispose(); } catch (e) { /* ignore */ }
    if (s.pane.parentNode) s.pane.parentNode.removeChild(s.pane);
    state.sessions.splice(idx, 1);
    if (state.activeId === id) {
      var next = state.sessions[Math.min(idx, state.sessions.length - 1)];
      activate(next ? next.id : 0);
    } else {
      renderRail();
    }
  }

  function newSession(shell) {
    el.shellMenu.hidden = true;
    createSession(shell);
  }

  /* ---------- settings ---------- */

  var settingsDialog = document.getElementById('settings-dialog');
  var settingsHint = document.getElementById('settings-hint');

  function fillSettings(s) {
    document.getElementById('s-shell').value = s.shell || 'pwsh';
    document.getElementById('s-shellPath').value = s.shellPath || '';
    document.getElementById('s-startDir').value = s.startDir || '';
    document.getElementById('s-fontFamily').value = s.fontFamily || '';
    document.getElementById('s-fontSize').value = s.fontSize || 14;
    document.getElementById('s-scrollback').value = s.scrollback || 8000;
    document.getElementById('s-cursorStyle').value = s.cursorStyle || 'bar';
    document.getElementById('s-logLevel').value = s.logLevel || 'debug';
    document.getElementById('s-probeUrl').value = s.probeUrl || '';
    document.getElementById('about-version').textContent = '1.1.0';
    document.getElementById('about-installId').textContent = s.installId || '—';
    document.getElementById('about-logDir').textContent = s.logDir || '—';
    document.getElementById('about-settingsPath').textContent = s.settingsPath || '—';
    document.getElementById('field-shellPath').hidden = (s.shell !== 'custom');
  }

  function openSettings() {
    api.call('settings.get', {}).then(function (s) {
      state.settings = s;
      fillSettings(s);
      settingsHint.hidden = true;
      settingsDialog.showModal();
    }).catch(function (err) { toast(err.message); });
  }

  document.getElementById('s-shell').addEventListener('change', function () {
    document.getElementById('field-shellPath').hidden = this.value !== 'custom';
  });

  document.getElementById('settings-form').addEventListener('submit', function (ev) {
    ev.preventDefault();
    var payload = {
      shell: document.getElementById('s-shell').value,
      shellPath: document.getElementById('s-shellPath').value.trim(),
      startDir: document.getElementById('s-startDir').value.trim(),
      fontFamily: document.getElementById('s-fontFamily').value.trim() || 'Cascadia Mono',
      fontSize: parseInt(document.getElementById('s-fontSize').value, 10) || 14,
      scrollback: parseInt(document.getElementById('s-scrollback').value, 10) || 8000,
      cursorStyle: document.getElementById('s-cursorStyle').value,
      logLevel: document.getElementById('s-logLevel').value,
      probeUrl: document.getElementById('s-probeUrl').value.trim()
    };
    api.call('settings.set', payload).then(function (res) {
      state.settings = Object.assign({}, state.settings, payload);
      applyTermOptions();
      settingsDialog.close();
      toast(res.saved ? '设置已保存' : '未能写入 settings.json');
    }).catch(function (err) {
      settingsHint.textContent = err.message;
      settingsHint.hidden = false;
    });
  });

  function applyTermOptions() {
    var opt = termOptions();
    state.sessions.forEach(function (s) {
      s.term.options.fontFamily = opt.fontFamily;
      s.term.options.fontSize = opt.fontSize;
      s.term.options.scrollback = opt.scrollback;
      s.term.options.cursorStyle = opt.cursorStyle;
      try { s.fit.fit(); } catch (e) { /* ignore */ }
    });
  }

  document.getElementById('btn-settings-cancel').addEventListener('click', function () {
    settingsDialog.close();
  });

  document.getElementById('btn-probe').addEventListener('click', function () {
    var box = document.getElementById('probe-result');
    box.textContent = '正在测速…';
    api.call('net.probe', { url: document.getElementById('s-probeUrl').value.trim() }).catch(function (err) {
      box.textContent = err.message;
    });
  });

  document.getElementById('btn-open-logdir').addEventListener('click', function () {
    api.call('log.revealDir', {}).catch(function (err) { toast(err.message); });
  });

  /* ---------- builtin command palette ---------- */

  var cmdDialog = document.getElementById('cmd-dialog');
  var cmdLine = document.getElementById('cmd-line');

  function openCmdDialog() {
    cmdDialog.showModal();
    setTimeout(function () { cmdLine.focus(); }, 30);
  }

  document.getElementById('btn-cmd').addEventListener('click', openCmdDialog);
  document.getElementById('btn-cmd-cancel').addEventListener('click', function () { cmdDialog.close(); });

  Array.prototype.forEach.call(document.querySelectorAll('.chip'), function (chip) {
    chip.addEventListener('click', function () {
      cmdLine.value = chip.dataset.cmd;
      cmdLine.focus();
    });
  });

  document.getElementById('cmd-form').addEventListener('submit', function (ev) {
    ev.preventDefault();
    var line = cmdLine.value.trim();
    if (!line) return;
    cmdDialog.close();
    var s = active();
    if (s) {
      s.term.writeln('\x1b[38;5;39m❯ bitflow ' + line + '\x1b[0m');
    }
    cmdLine.value = '';
    api.call('term.exec', { line: line }).catch(function (err) {
      if (s) s.term.writeln('\x1b[31m' + err.message + '\x1b[0m');
    });
  });

  function writeResult(msg) {
    var s = active();
    if (!s) return;
    msg.lines.forEach(function (l) {
      var color = '0';
      if (l.kind === 'err') color = '31';
      else if (l.kind === 'info') color = '36';
      else if (l.kind === 'echo') color = '90';
      s.term.writeln(l.text ? '\x1b[' + color + 'm' + l.text + '\x1b[0m' : '');
    });
  }

  /* ---------- bridge ---------- */

  api.on(function (msg) {
    if (msg.type === 'term.data') {
      state.sessions.forEach(function (s) {
        if (s.id !== msg.id) return;
        var text = s.decoder.decode(b64ToBytes(msg.data), { stream: true });
        s.term.write(text);
      });
      return;
    }

    if (msg.type === 'term.result') {
      writeResult(msg);
      return;
    }

    if (msg.type === 'tick') {
      (msg.sessions || []).forEach(function (info) {
        state.sessions.forEach(function (s) {
          if (s.id !== info.id) return;
          if (s.pid !== info.pid) {
            s.pid = info.pid;
            if (s.id === state.activeId) el.statPid.textContent = 'pid ' + info.pid;
          }
          if (s.alive && !info.alive) {
            s.alive = false;
            s.term.writeln('\r\n\x1b[90m[会话已退出]\x1b[0m');
            renderRail();
          }
        });
      });
      (msg.logs || []).forEach(function (rec) {
        if (rec.level === 'error' || rec.level === 'fatal') console.warn('[bitflow]', rec.text);
      });
      return;
    }

    if (msg.type === 'probe') {
      var box = document.getElementById('probe-result');
      if (msg.ok) {
        var mb = (msg.received / 1048576).toFixed(2);
        var speed = (msg.speed / 1048576).toFixed(2);
        box.textContent = '状态 ' + msg.status + ' · ' + msg.ms.toFixed(0) + ' ms · ' + mb + ' MB · ' + speed + ' MB/s';
      } else {
        box.textContent = '测速失败：' + (msg.error || ('HTTP ' + msg.status));
      }
      return;
    }

    if (msg.type === 'theme') {
      state.theme = msg.theme;
      document.documentElement.dataset.theme = msg.theme;
      state.sessions.forEach(function (s) { s.term.options.theme = themeColors(); });
    }
  });

  /* ---------- layout ---------- */

  function fitActive() {
    var s = active();
    if (!s) return;
    try {
      s.fit.fit();
      el.statSize.textContent = s.term.cols + ' × ' + s.term.rows;
    } catch (e) { /* ignore */ }
  }

  var fitTimer = 0;
  window.addEventListener('resize', function () {
    clearTimeout(fitTimer);
    fitTimer = setTimeout(fitActive, 80);
  });

  /* ---------- wire up ---------- */

  el.newBtn.addEventListener('click', function (ev) {
    ev.stopPropagation();
    el.shellMenu.hidden = !el.shellMenu.hidden;
  });

  el.shellMenu.addEventListener('click', function (ev) {
    var btn = ev.target.closest('.menu-item');
    if (!btn) return;
    newSession(btn.dataset.shell);
  });

  document.addEventListener('click', function () {
    el.shellMenu.hidden = true;
  });

  el.emptyNew.addEventListener('click', function () {
    newSession(state.settings ? state.settings.shell : 'pwsh');
  });

  el.clearBtn.addEventListener('click', function () {
    var s = active();
    if (s) s.term.clear();
  });

  el.settingsBtn.addEventListener('click', openSettings);

  document.addEventListener('keydown', function (ev) {
    if (ev.ctrlKey && ev.shiftKey && ev.key.toLowerCase() === 'p') {
      ev.preventDefault();
      openCmdDialog();
    }
  });

  api.call('settings.get', {}).then(function (s) {
    state.settings = s;
    state.theme = document.documentElement.dataset.theme || 'light';
    renderRail();
    createSession(s.shell);
  }).catch(function (err) {
    renderRail();
    fatal('读取设置失败：' + err.message);
  });
})();