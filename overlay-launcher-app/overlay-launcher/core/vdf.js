// Minimal parser for Valve's text format (libraryfolders.vdf). Enough for nested "key" "value" / "key" { ... }.
function parseVdf(text) {
  let i = 0;
  const n = text.length;

  function skipSpaces() {
    while (i < n) {
      const c = text[i];
      if (c === ' ' || c === '\t' || c === '\r' || c === '\n') {
        i++;
      } else if (c === '/' && text[i + 1] === '/') {
        while (i < n && text[i] !== '\n') i++;
      } else {
        break;
      }
    }
  }

  function readString() {
    i++; // opening quote
    let out = '';
    while (i < n && text[i] !== '"') {
      if (text[i] === '\\' && i + 1 < n) {
        const next = text[i + 1];
        out += next === 'n' ? '\n' : next === 't' ? '\t' : next;
        i += 2;
      } else {
        out += text[i++];
      }
    }
    i++; // closing quote
    return out;
  }

  function readObject() {
    const obj = {};
    for (;;) {
      skipSpaces();
      if (i >= n) return obj;
      if (text[i] === '}') {
        i++;
        return obj;
      }
      if (text[i] !== '"') throw new Error(`Unexpected character "${text[i]}" at ${i}`);
      const key = readString();
      skipSpaces();
      if (text[i] === '{') {
        i++;
        obj[key] = readObject();
      } else if (text[i] === '"') {
        obj[key] = readString();
      } else {
        throw new Error(`Unexpected token after key "${key}" at ${i}`);
      }
    }
  }

  return readObject();
}

module.exports = { parseVdf };
