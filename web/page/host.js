// The browser side of the editor. It queues input, shows pixels and gives access to files. It never calls into the
// WebAssembly module: the module asks for what it needs whenever it waits.
'use strict';

const LCE = globalThis.LCE = {
	events: [], added: [], dropped: [], unsaved: false, wake: null
};

(() => {
	const canvas = document.getElementById('screen');
	const keys = document.getElementById('keys');
	const context = canvas.getContext('2d', { alpha: false, willReadFrequently: true });
	const ratio = Math.max(0.5, window.devicePixelRatio || 1);
	const Event = { Move: 1, Down: 2, Up: 3, Wheel: 4, KeyDown: 5, KeyUp: 6, Leave: 7, Resize: 8, Drop: 9, Close: 10, Blur: 11 };

	function push(...event) {
		const last = LCE.events[LCE.events.length - 1];
		if (event[0] === Event.Move && last && last[0] === Event.Move) LCE.events.pop();
		LCE.events.push(event);
		if (LCE.wake) LCE.wake();
	}

	// Waiting

	const channel = new MessageChannel();
	const turns = [];
	channel.port1.onmessage = () => turns.shift()();
	const nextTurn = () => new Promise(resolve => { turns.push(resolve); channel.port2.postMessage(0); });

	LCE.wait = milliseconds => {
		if (milliseconds <= 0 || LCE.events.length) return nextTurn();
		return new Promise(resolve => {
			const done = () => { clearTimeout(timer); LCE.wake = null; resolve(); };
			const timer = setTimeout(done, milliseconds);
			LCE.wake = done;
		});
	};

	// Screen

	function resize() {
		const width = Math.max(1, Math.round(innerWidth * ratio)), height = Math.max(1, Math.round(innerHeight * ratio));
		if (canvas.width === width && canvas.height === height) return false;
		const keep = canvas.width > 1 && canvas.height > 1 ? context.getImageData(0, 0, canvas.width, canvas.height) : null;
		canvas.width = width;
		canvas.height = height;
		context.fillStyle = '#282828';
		context.fillRect(0, 0, width, height);
		if (keep) context.putImageData(keep, 0, 0);
		return true;
	}
	resize();
	addEventListener('resize', () => { if (resize()) push(Event.Resize); });
	document.addEventListener('fullscreenchange', () => { resize(); push(Event.Resize); });

	LCE.screen = what => what === 0 ? canvas.width : what === 1 ? canvas.height : Math.round(96 * ratio);
	LCE.present = (memory, pixels, x, y, width, height) => {
		context.putImageData(new ImageData(new Uint8ClampedArray(memory, pixels, width * height * 4), width, height), x, y);
	};
	const cursors = { 32512: 'default', 32513: 'text', 32514: 'wait', 32515: 'crosshair', 32642: 'nwse-resize', 32643: 'nesw-resize', 32644: 'ew-resize',
		32645: 'ns-resize', 32646: 'move', 32648: 'not-allowed', 32649: 'pointer', 32650: 'progress' };
	LCE.cursor = id => { canvas.style.cursor = cursors[id] || 'default'; };

	let audio = null;
	LCE.beep = serious => {
		try {
			audio = audio || new AudioContext();
			const tone = audio.createOscillator(), volume = audio.createGain();
			tone.frequency.value = serious ? 520 : 660;
			volume.gain.setValueAtTime(0.05, audio.currentTime);
			volume.gain.exponentialRampToValueAtTime(0.0005, audio.currentTime + 0.18);
			tone.connect(volume).connect(audio.destination);
			tone.start();
			tone.stop(audio.currentTime + 0.2);
		} catch (error) { /* no sound */ }
	};

	// Mouse

	const modifiers = e => (e.shiftKey ? 1 : 0) | (e.ctrlKey || e.metaKey ? 2 : 0) | (e.altKey ? 4 : 0);
	const place = e => [Math.floor(e.clientX * ratio), Math.floor(e.clientY * ratio)];
	canvas.addEventListener('pointermove', e => push(Event.Move, ...place(e), modifiers(e)));
	canvas.addEventListener('mousedown', e => { e.preventDefault(); keys.focus(); push(Event.Down, ...place(e), modifiers(e), e.button); });
	canvas.addEventListener('mouseup', e => { e.preventDefault(); push(Event.Up, ...place(e), modifiers(e), e.button); });
	canvas.addEventListener('pointerdown', e => { try { canvas.setPointerCapture(e.pointerId); } catch (error) { /* synthetic event */ } });
	canvas.addEventListener('pointerleave', () => push(Event.Leave));
	addEventListener('contextmenu', e => e.preventDefault());
	const turned = [0, 0];
	canvas.addEventListener('wheel', e => {
		e.preventDefault();
		const unit = e.deltaMode === 1 ? 40 : e.deltaMode === 2 ? 800 : 1.2;
		const across = e.shiftKey && !e.deltaX ? 0 : e.deltaX;
		[-e.deltaY * unit, across * unit].forEach((amount, axis) => {
			if (Math.sign(amount) !== Math.sign(turned[axis])) turned[axis] = 0;
			turned[axis] += amount;
			const steps = Math.trunc((turned[axis] + Math.sign(amount) * 1e-6) / 120);
			if (!steps) return;
			turned[axis] -= steps * 120;
			push(Event.Wheel, ...place(e), modifiers(e), steps * 120, axis);
		});
	}, { passive: false });

	// Keyboard

	const codes = { Minus: 0xbd, Equal: 0xbb, Comma: 0xbc, Period: 0xbe, Quote: 0xde, Semicolon: 0xba, Slash: 0xbf, Backquote: 0xc0, BracketLeft: 0xdb,
		Backslash: 0xdc, BracketRight: 0xdd };
	const characters = { Enter: 13, Backspace: 8, Tab: 9, Escape: 27 };

	function character(e) {
		if (e.key === 'Enter' && e.ctrlKey) return 10;
		if (e.key === 'Backspace' && e.ctrlKey) return 127;
		if (characters[e.key]) return characters[e.key];
		if ([...e.key].length !== 1) return 0;
		const code = e.key.codePointAt(0);
		if ((e.ctrlKey || e.metaKey) && !e.altKey) return /[a-z]/i.test(e.key) ? code & 31 : 0;
		return code;
	}

	// Left to the browser: developer tools and reloading.
	const reserved = e => e.key === 'F12' || (e.ctrlKey && e.shiftKey && /^[ijc]$/i.test(e.key)) || (e.ctrlKey && !e.altKey && /^r$/i.test(e.key));

	// Accents, input methods and on-screen keyboards deliver finished text instead of keys. It arrives in a hidden field.
	const composed = e => e.isComposing || e.keyCode === 229 || e.key === 'Dead' || e.key === 'Unidentified';
	const packet = 0xe7;
	function insert() {
		const text = keys.value;
		keys.value = '';
		for (const c of text) {
			push(Event.KeyDown, packet, c === '\n' ? 13 : c.codePointAt(0), 0, 0);
			push(Event.KeyUp, packet, 0, 0, 0);
		}
	}
	keys.addEventListener('input', e => { if (!e.isComposing) insert(); });
	keys.addEventListener('compositionend', () => setTimeout(insert));

	let pasted = null, waitingPaste = null;
	addEventListener('keydown', e => {
		if (reserved(e) || composed(e)) return;
		const key = [Event.KeyDown, codes[e.code] || e.keyCode, character(e), modifiers(e), e.repeat ? 1 : 0];
		if ((e.ctrlKey || e.metaKey) && !e.altKey && /^v$/i.test(e.key)) {
			// The paste event that follows carries the clipboard text, without needing a permission.
			const send = () => { clearTimeout(waitingPaste); waitingPaste = null; push(...key); };
			LCE.onPaste = send;
			waitingPaste = setTimeout(send, 120);
			return;
		}
		e.preventDefault();
		push(...key);
	});
	addEventListener('keyup', e => {
		if (reserved(e) || composed(e)) return;
		e.preventDefault();
		push(Event.KeyUp, codes[e.code] || e.keyCode, 0, modifiers(e), 0);
	});
	addEventListener('paste', e => {
		e.preventDefault();
		pasted = { text: e.clipboardData.getData('text/plain'), at: performance.now() };
		if (waitingPaste !== null && LCE.onPaste) LCE.onPaste();
	});
	let copied = '';
	LCE.copy = text => {
		copied = text;
		pasted = null;
		if (navigator.clipboard) navigator.clipboard.writeText(text).catch(() => {});
	};
	LCE.paste = async () => {
		if (pasted && performance.now() - pasted.at < 1500) return pasted.text;
		try { return await navigator.clipboard.readText(); } catch (error) { return copied; }
	};

	// Leaving the page. Settings are saved as soon as it is hidden, because a closing page gets no later chance.

	addEventListener('blur', () => push(Event.Blur));
	document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'hidden') push(Event.Close); });
	addEventListener('pagehide', () => push(Event.Close));
	addEventListener('beforeunload', e => { if (LCE.unsaved) { e.preventDefault(); e.returnValue = ''; } });

	// Files. Paths stand for file handles, so that saving goes back to the same file on disk.

	const root = 'C:\\Files';
	const handles = new Map(); // lower case path -> { path, handle } or { path, file }
	const folders = new Map(); // lower case path -> directory handle
	const parent = path => path.slice(0, path.lastIndexOf('\\'));
	const base = path => path.slice(path.lastIndexOf('\\') + 1);

	function database(mode, use) {
		return new Promise(resolve => {
			let request;
			try { request = indexedDB.open('lce-ui-editor', 1); } catch (error) { resolve(null); return; }
			request.onupgradeneeded = () => request.result.createObjectStore('handles');
			request.onerror = () => resolve(null);
			request.onsuccess = () => {
				const transaction = request.result.transaction('handles', mode);
				const result = use(transaction.objectStore('handles'));
				transaction.oncomplete = () => { request.result.close(); resolve(result && result.result); };
				transaction.onerror = transaction.onabort = () => { request.result.close(); resolve(null); };
			};
		});
	}
	const remember = entry => database('readwrite', store => store.put({ path: entry.path, handle: entry.handle, used: Date.now() }, entry.path.toLowerCase()));

	const stored = 'lce-file:';
	const encode = bytes => { let text = ''; for (const byte of bytes) text += String.fromCharCode(byte); return btoa(text); };
	const decode = text => Uint8Array.from(atob(text), c => c.charCodeAt(0));

	LCE.restore = async () => {
		try {
			for (const key of Object.keys(localStorage)) {
				if (!key.startsWith(stored)) continue;
				const bytes = decode(localStorage.getItem(key));
				LCE.added.push({ path: key.slice(stored.length), size: bytes.length, bytes });
			}
		} catch (error) { console.warn('settings', error); }
		const known = await database('readonly', store => store.getAll()) || [];
		known.sort((a, b) => b.used - a.used);
		for (const entry of known.slice(60)) database('readwrite', store => store.delete(entry.path.toLowerCase()));
		for (const entry of known.slice(0, 60)) {
			handles.set(entry.path.toLowerCase(), { path: entry.path, handle: entry.handle });
			LCE.added.push({ path: entry.path, size: 0 });
		}
	};
	LCE.store = (path, bytes) => {
		try {
			if (bytes) localStorage.setItem(stored + path, encode(bytes));
			else localStorage.removeItem(stored + path);
		} catch (error) { console.warn('settings', error); }
	};

	async function allowed(handle, mode) {
		if (!handle.queryPermission) return true;
		if (await handle.queryPermission({ mode }) === 'granted') return true;
		return await handle.requestPermission({ mode }) === 'granted';
	}

	LCE.read = async path => {
		const entry = handles.get(path.toLowerCase());
		if (!entry) return null;
		try {
			let file = entry.file;
			if (entry.handle) {
				if (!await allowed(entry.handle, 'read')) return null;
				file = await entry.handle.getFile();
				remember(entry);
			}
			return new Uint8Array(await file.arrayBuffer());
		} catch (error) { console.warn(path, error); return null; }
	};

	LCE.write = async (path, bytes) => {
		let entry = handles.get(path.toLowerCase());
		const folder = folders.get(parent(path).toLowerCase());
		try {
			if ((!entry || !entry.handle) && folder) {
				if (!await allowed(folder, 'readwrite')) return false;
				entry = { path, handle: await folder.getFileHandle(base(path), { create: true }) };
				handles.set(path.toLowerCase(), entry);
			}
			if (entry && entry.handle && entry.handle.createWritable) {
				if (!await allowed(entry.handle, 'readwrite')) return false;
				const stream = await entry.handle.createWritable();
				await stream.write(bytes);
				await stream.close();
				remember(entry);
				return true;
			}
		} catch (error) { console.warn(path, error); return false; }
		const link = document.createElement('a');
		const blob = new Blob([bytes], { type: 'application/octet-stream' });
		link.href = URL.createObjectURL(blob);
		link.download = base(path);
		link.click();
		setTimeout(() => URL.revokeObjectURL(link.href), 60000);
		handles.set(path.toLowerCase(), { path, file: blob });
		return true;
	};

	// Files picked together go into one folder, so that a document finds the libraries picked with it. A different
	// file with the same name gets a folder of its own.
	async function same(a, b) {
		if (a.handle && b.handle) return a.handle.isSameEntry(b.handle);
		return !a.handle && !b.handle;
	}
	async function register(items) {
		for (let number = 1; ; ++number) {
			const folder = number === 1 ? root : `${root} (${number})`;
			let clash = false;
			for (const item of items) {
				const old = handles.get(`${folder}\\${item.name}`.toLowerCase());
				if (old && !await same(old, item)) clash = true;
			}
			if (clash) continue;
			return items.map(item => {
				const path = `${folder}\\${item.name}`;
				handles.set(path.toLowerCase(), { path, handle: item.handle, file: item.file });
				LCE.added.push({ path, size: item.file ? item.file.size : 0 });
				return path;
			});
		}
	}

	async function mount(handle) {
		let path = `${root}\\${handle.name}`;
		for (let number = 2; folders.has(path.toLowerCase()) && !await folders.get(path.toLowerCase()).isSameEntry(handle); ++number)
			path = `${root}\\${handle.name} (${number})`;
		let count = 0;
		const list = async (directory, at, depth) => {
			folders.set(at.toLowerCase(), directory);
			LCE.added.push({ path: at, size: -1 });
			for await (const child of directory.values()) {
				const childPath = `${at}\\${child.name}`;
				if (child.kind === 'directory') {
					if (depth < 4) await list(child, childPath, depth + 1);
				} else if (++count <= 20000) {
					handles.set(childPath.toLowerCase(), { path: childPath, handle: child });
					LCE.added.push({ path: childPath, size: 0 });
				}
			}
		};
		await list(handle, path, 0);
		return path;
	}

	// "Description\n*.a;*.b\n" pairs, as the editor's file dialogs define them.
	function types(filters) {
		const lines = filters.split('\n').filter(Boolean), out = [];
		for (let i = 0; i + 1 < lines.length; i += 2) {
			const extensions = lines[i + 1].split(';').map(p => p.replace('*', '')).filter(p => /^\.[a-z0-9]+$/i.test(p));
			if (extensions.length) out.push({ description: lines[i].replace(/\s*\(.*\)$/, ''), accept: { 'application/octet-stream': extensions } });
		}
		return out;
	}
	const cancelled = error => error && error.name === 'AbortError';

	// With several files, open the one that is not a library.
	const main = paths => paths.find(path => !/^skin/i.test(base(path))) || paths[0];

	LCE.open = async filters => {
		const accepted = types(filters);
		if (window.showOpenFilePicker) {
			try {
				const picked = await showOpenFilePicker({ multiple: true, types: accepted });
				LCE.startIn = picked[0];
				return main(await register(picked.map(handle => ({ name: handle.name, handle }))));
			} catch (error) {
				if (!cancelled(error)) console.warn(error);
				return '';
			}
		}
		const files = await new Promise(resolve => {
			const input = document.createElement('input');
			input.type = 'file';
			input.multiple = true;
			input.accept = accepted.flatMap(type => Object.values(type.accept).flat()).join(',');
			input.onchange = () => resolve([...input.files]);
			input.oncancel = () => resolve([]);
			input.click();
		});
		return files.length ? main(await register(files.map(file => ({ name: file.name, file })))) : '';
	};

	LCE.save = async (filters, suggested) => {
		if (!window.showSaveFilePicker) return undefined;
		try {
			const name = base('\\' + suggested);
			const accepted = types(filters);
			const extension = name.includes('.') ? name.slice(name.lastIndexOf('.')).toLowerCase() : '';
			accepted.sort((a, b) => b.accept['application/octet-stream'].includes(extension) - a.accept['application/octet-stream'].includes(extension));
			const handle = await showSaveFilePicker({ suggestedName: name, types: accepted });
			const old = handles.get(suggested.toLowerCase());
			if (old && old.handle && await old.handle.isSameEntry(handle)) return suggested;
			const folder = suggested.includes('\\') ? parent(suggested) : root;
			let path = `${folder}\\${handle.name}`;
			for (let number = 2; handles.has(path.toLowerCase()); ++number) {
				const other = handles.get(path.toLowerCase());
				if (!other.handle || await other.handle.isSameEntry(handle)) break;
				path = `${root} (${number})\\${handle.name}`;
			}
			handles.set(path.toLowerCase(), { path, handle });
			return path;
		} catch (error) {
			if (!cancelled(error)) console.warn(error);
			return '';
		}
	};

	// Browsers without directory handles, such as Firefox, hand over a folder through a file field instead. Its files
	// are only kept until the page is closed.
	async function chooseFiles() {
		const files = await new Promise(resolve => {
			const input = document.createElement('input');
			input.type = 'file';
			input.webkitdirectory = true;
			input.onchange = () => resolve([...input.files]);
			input.oncancel = () => resolve([]);
			input.click();
		});
		if (!files.length) return '';
		const top = files[0].webkitRelativePath.split('/')[0] || 'Folder';
		const path = `${root}\\${top}`;
		const made = new Set([path.toLowerCase()]);
		LCE.added.push({ path, size: -1 });
		let count = 0;
		for (const file of files) {
			const parts = file.webkitRelativePath.split('/').slice(1);
			if (!parts.length || parts.length > 5 || !/\.(fui|swf|arc)$/i.test(file.name) || ++count > 20000) continue;
			for (let i = 1; i < parts.length; ++i) {
				const folder = `${path}\\${parts.slice(0, i).join('\\')}`;
				if (!made.has(folder.toLowerCase())) { made.add(folder.toLowerCase()); LCE.added.push({ path: folder, size: -1 }); }
			}
			const filePath = `${path}\\${parts.join('\\')}`;
			handles.set(filePath.toLowerCase(), { path: filePath, file });
			LCE.added.push({ path: filePath, size: file.size });
		}
		return path;
	}

	LCE.folder = async () => {
		if (!window.showDirectoryPicker) return chooseFiles();
		try {
			const chosen = await showDirectoryPicker({ mode: 'readwrite', startIn: LCE.startIn || 'documents' });
			LCE.startIn = chosen;
			return await mount(chosen);
		} catch (error) {
			if (!cancelled(error)) console.warn(error);
			return '';
		}
	};

	addEventListener('dragover', e => { e.preventDefault(); e.dataTransfer.dropEffect = 'copy'; });
	addEventListener('drop', async e => {
		e.preventDefault();
		// Everything has to be asked for before the first wait.
		const pending = [...e.dataTransfer.items].filter(item => item.kind === 'file').map(item => ({
			handle: item.getAsFileSystemHandle ? item.getAsFileSystemHandle().catch(() => null) : null, file: item.getAsFile()
		}));
		const files = [];
		for (const item of pending) {
			const handle = await item.handle;
			if (handle && handle.kind === 'directory') LCE.dropped.push({ path: await mount(handle), folder: true });
			else if (handle) files.push({ name: handle.name, handle });
			else if (item.file) files.push({ name: item.file.name, file: item.file });
		}
		const wanted = files.filter(file => /\.(fui|swf|arc)$/i.test(file.name));
		if (files.length) {
			const paths = await register(files);
			const documents = paths.filter(path => !wanted.length || /\.(fui|swf|arc)$/i.test(path));
			const alone = documents.filter(path => !/^skin/i.test(base(path)));
			for (const path of alone.length ? alone : documents) LCE.dropped.push({ path, folder: false });
		}
		if (LCE.dropped.length) push(Event.Drop);
	});

	// Starting

	const message = document.getElementById('message'), text = document.getElementById('text'), again = document.getElementById('again');
	again.onclick = () => location.reload();
	LCE.closed = () => {
		LCE.unsaved = false;
		text.textContent = 'LCE UI Editor is closed.';
		again.hidden = false;
		message.hidden = false;
		canvas.style.visibility = 'hidden';
	};
	LCE.fail = reason => {
		text.textContent = reason;
		again.hidden = true;
		message.hidden = false;
	};
	globalThis.Module = {
		canvas,
		onRuntimeInitialized() { message.hidden = true; keys.focus(); },
		onAbort(what) { LCE.fail(`The editor stopped working: ${what}. Reload the page to start again.`); }
	};
	if (!('Suspending' in WebAssembly)) {
		LCE.fail('This browser is missing a feature the editor needs (WebAssembly JavaScript Promise Integration). Use a current version of Chrome, Edge or another Chromium browser.');
		return;
	}
	const script = document.createElement('script');
	script.src = 'editor.js';
	script.onerror = () => LCE.fail('The editor could not be loaded.');
	document.body.append(script);
})();
