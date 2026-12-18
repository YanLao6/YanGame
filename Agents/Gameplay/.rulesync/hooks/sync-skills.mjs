#!/usr/bin/env node
import { spawnSync } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const SCRIPT_DIR = path.dirname(fileURLToPath(import.meta.url));
const PROJECT_ROOT = path.resolve(SCRIPT_DIR, '..', '..');
const SKILLS_DIR = path.join(PROJECT_ROOT, '.rulesync', 'skills');
const STATE_DIR = path.join(PROJECT_ROOT, '.claude', 'temp', 'rulesync-skill-sync');
const STATE_FILE = path.join(STATE_DIR, 'state.json');
const LOCK_FILE = path.join(STATE_DIR, 'sync.lock');
const LOG_FILE = path.join(STATE_DIR, 'sync.log');

const LOCK_TIMEOUT_MS = 30000;
const STALE_LOCK_MS = 90000;
const MAX_LOG_BYTES = 64 * 1024;
const GENERATE_TIMEOUT_MS = 50000;

const READ_ONLY_TOOLS = new Set([
  'read_file',
  'view_file',
  'view_file_outline',
  'view_code_item',
  'grep',
  'grep_search',
  'glob',
  'find_by_name',
  'list_dir',
  'ls',
  'read',
  'webfetch',
  'websearch',
  'search_web',
  'update_focus',
  'update_steps',
  'ask_question',
  'list_plugin_accounts',
  'manage_task',
  'manage_subagents',
  'send_message',
  'schedule',
  'search_marketplace',
  'todo_write',
  'todowrite',
  'task_boundary',
]);

const FILE_MUTATION_TOOLS = new Set([
  'write_file',
  'edit_file',
  'write_to_file',
  'replace_file_content',
  'multi_replace_file_content',
  'delete_file',
  'move_file',
  'write',
  'edit',
  'multiedit',
  'notebookedit',
  'create_file',
  'replace_string_in_file',
  'insert_edit_into_file',
  'delete',
  'patch',
]);

const PATH_KEYS = [
  'Path',
  'TargetFile',
  'file_path',
  'filePath',
  'path',
  'target_file',
  'notebook_path',
  'source',
  'destination',
  'dest',
  'new_path',
  'old_path',
  'target_path',
];

function sleepMs(ms) {
  Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
}

function readStdinJson() {
  let raw = '';
  try {
    raw = fs.readFileSync(0, 'utf8');
  } catch {
    return null;
  }
  const trimmed = raw.trim();
  if (!trimmed) return null;
  try {
    const parsed = JSON.parse(trimmed);
    return parsed && typeof parsed === 'object' ? parsed : null;
  } catch {
    return null;
  }
}

function normalizeForCompare(p) {
  const resolved = path.resolve(p);
  return process.platform === 'win32' ? resolved.toLowerCase() : resolved;
}

const NORMALIZED_SKILLS_DIR = normalizeForCompare(SKILLS_DIR);

function isInsideSkillsDir(candidatePath, baseCwd) {
  if (typeof candidatePath !== 'string' || !candidatePath.trim()) return false;
  const trimmed = candidatePath.trim();
  const normalizedSlashes = trimmed.replaceAll('\\', '/').toLowerCase();
  if (
    normalizedSlashes.includes('/.rulesync/skills') ||
    normalizedSlashes.startsWith('.rulesync/skills')
  ) {
    return true;
  }
  const abs = path.isAbsolute(trimmed) ? trimmed : path.resolve(baseCwd || PROJECT_ROOT, trimmed);
  const norm = normalizeForCompare(abs);
  return norm === NORMALIZED_SKILLS_DIR || norm.startsWith(NORMALIZED_SKILLS_DIR + path.sep);
}

function extractCandidatePaths(payload, toolArgs) {
  const out = [];
  if (payload && typeof payload.file_path === 'string') out.push(payload.file_path);
  if (payload && typeof payload.filePath === 'string') out.push(payload.filePath);
  if (payload && typeof payload.path === 'string') out.push(payload.path);
  if (!toolArgs || typeof toolArgs !== 'object') return out;
  for (const key of PATH_KEYS) {
    const val = toolArgs[key];
    if (typeof val === 'string') out.push(val);
  }
  for (const arrKey of ['paths', 'files', 'edits']) {
    const arr = toolArgs[arrKey];
    if (Array.isArray(arr)) {
      for (const item of arr) {
        if (typeof item === 'string') out.push(item);
        else if (item && typeof item === 'object') {
          for (const key of PATH_KEYS) {
            if (typeof item[key] === 'string') out.push(item[key]);
          }
        }
      }
    }
  }
  return out;
}

function shouldSkipFromPayload(payload, eventName) {
  if (!payload) return false;

  if (eventName === 'afterFileEdit') {
    const candidates = extractCandidatePaths(payload, null);
    if (candidates.length > 0 && !candidates.some((p) => isInsideSkillsDir(p, payload.cwd))) {
      return true;
    }
    return false;
  }

  const toolName = String(payload.toolCall?.name || payload.tool_name || payload.toolName || '');
  if (!toolName) return false;

  const lower = toolName.toLowerCase();
  if (READ_ONLY_TOOLS.has(lower)) return true;

  if (FILE_MUTATION_TOOLS.has(lower)) {
    const toolArgs = payload.toolCall?.args || payload.tool_input || payload.toolInput || payload.toolArgs;
    const candidates = extractCandidatePaths(payload, toolArgs);
    if (candidates.length > 0 && !candidates.some((p) => isInsideSkillsDir(p, payload.cwd))) {
      return true;
    }
  }

  return false;
}

function readState() {
  try {
    const parsed = JSON.parse(fs.readFileSync(STATE_FILE, 'utf8'));
    if (parsed && typeof parsed === 'object' && typeof parsed.treeHash === 'string') {
      return parsed;
    }
  } catch {
    // State file missing or unreadable; treat as unsynced.
  }
  return null;
}

function writeState(state) {
  fs.mkdirSync(STATE_DIR, { recursive: true });
  const tmp = `${STATE_FILE}.${process.pid}.tmp`;
  fs.writeFileSync(tmp, JSON.stringify(state), 'utf8');
  fs.renameSync(tmp, STATE_FILE);
}

function computeSkillsSnapshot(cachedState) {
  const files = {};
  if (fs.existsSync(SKILLS_DIR)) {
    const walk = (dir, isTopLevel) => {
      let entries;
      try {
        entries = fs.readdirSync(dir, { withFileTypes: true });
      } catch {
        return;
      }
      for (const entry of entries) {
        if (isTopLevel && entry.name.startsWith('.')) continue;
        if (entry.name === '.DS_Store' || entry.name === 'Thumbs.db') continue;
        const fullPath = path.join(dir, entry.name);
        if (entry.isDirectory()) {
          walk(fullPath, false);
        } else if (entry.isFile()) {
          let stat;
          try {
            stat = fs.statSync(fullPath);
          } catch {
            continue;
          }
          const relPath = path.relative(SKILLS_DIR, fullPath).replaceAll('\\', '/');
          const cached = cachedState?.files?.[relPath];
          let sha1;
          if (cached && cached.size === stat.size && cached.mtimeMs === stat.mtimeMs && cached.sha1) {
            sha1 = cached.sha1;
          } else {
            const buf = fs.readFileSync(fullPath);
            sha1 = crypto.createHash('sha1').update(buf).digest('hex');
          }
          files[relPath] = { size: stat.size, mtimeMs: stat.mtimeMs, sha1 };
        }
      }
    };
    walk(SKILLS_DIR, true);
  }

  const ordered = Object.keys(files)
    .sort()
    .map((rel) => [rel, files[rel].sha1]);
  const treeHash = crypto.createHash('sha1').update(JSON.stringify(ordered)).digest('hex');
  return { treeHash, files, fileCount: ordered.length, updatedAt: new Date().toISOString() };
}

function appendLog(line) {
  try {
    fs.mkdirSync(STATE_DIR, { recursive: true });
    let existing = '';
    try {
      existing = fs.readFileSync(LOG_FILE, 'utf8');
    } catch {
      // ignore missing log
    }
    const next = existing.length > MAX_LOG_BYTES ? existing.slice(-Math.floor(MAX_LOG_BYTES / 2)) : existing;
    fs.writeFileSync(LOG_FILE, `${next}[${new Date().toISOString()}] ${line}\n`, 'utf8');
  } catch {
    // Logging must never break the hook.
  }
}

function acquireLock() {
  fs.mkdirSync(STATE_DIR, { recursive: true });
  const deadline = Date.now() + LOCK_TIMEOUT_MS;
  while (Date.now() < deadline) {
    try {
      const fd = fs.openSync(LOCK_FILE, 'wx');
      fs.writeFileSync(fd, String(process.pid), 'utf8');
      fs.closeSync(fd);
      return true;
    } catch (err) {
      if (err && err.code === 'EEXIST') {
        try {
          const stat = fs.statSync(LOCK_FILE);
          if (Date.now() - stat.mtimeMs > STALE_LOCK_MS) {
            fs.unlinkSync(LOCK_FILE);
            continue;
          }
        } catch {
          // Lock was removed concurrently.
        }
        sleepMs(100);
        continue;
      }
      return false;
    }
  }
  return false;
}

function releaseLock() {
  try {
    fs.unlinkSync(LOCK_FILE);
  } catch {
    // Ignore if already removed.
  }
}

function runRulesyncGenerate() {
  if (process.platform === 'win32') {
    const comspec = process.env.ComSpec || 'cmd.exe';
    return spawnSync(comspec, ['/d', '/s', '/c', 'npx --yes rulesync generate'], {
      cwd: PROJECT_ROOT,
      encoding: 'utf8',
      timeout: GENERATE_TIMEOUT_MS,
      stdio: ['ignore', 'pipe', 'pipe'],
      windowsHide: true,
    });
  }
  return spawnSync('npx', ['--yes', 'rulesync', 'generate'], {
    cwd: PROJECT_ROOT,
    encoding: 'utf8',
    timeout: GENERATE_TIMEOUT_MS,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
}

function syncIfNeeded(forceSync) {
  const preState = readState();
  const preSnap = computeSkillsSnapshot(preState);
  if (!forceSync && preState && preSnap.treeHash === preState.treeHash) {
    return { didSync: false, error: null };
  }

  if (!acquireLock()) {
    appendLog('warn: timed out waiting for sync lock');
    return { didSync: false, error: 'timed out waiting for sync lock' };
  }

  try {
    let didSync = false;
    for (let pass = 0; pass < 2; pass++) {
      const state = readState();
      const snap = computeSkillsSnapshot(state);
      if (!forceSync && state && snap.treeHash === state.treeHash) {
        return { didSync, error: null };
      }

      const res = runRulesyncGenerate();
      if (res.error || res.status !== 0) {
        const msg = (res.error?.message || res.stderr || res.stdout || `exit ${res.status}`).trim();
        appendLog(`error: npx rulesync generate failed: ${msg}`);
        return { didSync, error: msg };
      }

      writeState(snap);
      didSync = true;
      forceSync = false;

      const afterSnap = computeSkillsSnapshot(snap);
      if (afterSnap.treeHash === snap.treeHash) {
        appendLog(`synced ${snap.fileCount} skill files (hash=${snap.treeHash.slice(0, 10)})`);
        return { didSync: true, error: null };
      }
    }
    return { didSync, error: null };
  } finally {
    releaseLock();
  }
}

function emitOutput({ isAntigravity, isClaude, eventName, didSync, error }) {
  if (isAntigravity) {
    if (eventName === 'Stop') {
      process.stdout.write('{"decision":"allow"}\n');
    } else {
      process.stdout.write('{}\n');
    }
    return;
  }

  if (isClaude && eventName === 'PostToolUse') {
    if (error) {
      process.stdout.write(
        JSON.stringify({
          hookSpecificOutput: {
            hookEventName: 'PostToolUse',
            additionalContext: `检测到 .rulesync/skills 变更，但自动运行 npx rulesync generate 失败: ${error}`,
          },
        }) + '\n',
      );
      return;
    }
    if (didSync) {
      process.stdout.write(
        JSON.stringify({
          hookSpecificOutput: {
            hookEventName: 'PostToolUse',
            additionalContext: '检测到 .rulesync/skills 变更，已自动执行 npx rulesync generate 同步 skills。',
          },
        }) + '\n',
      );
      return;
    }
  }

  process.stdout.write('{}\n');
}

function main() {
  const args = new Set(process.argv.slice(2));
  if (args.has('--seed-only')) {
    const snap = computeSkillsSnapshot(null);
    writeState(snap);
    process.stdout.write(JSON.stringify({ seeded: snap.fileCount, treeHash: snap.treeHash }) + '\n');
    return;
  }

  const payload = readStdinJson();
  const isAntigravity = Boolean(
    payload &&
      ('hookEventName' in payload ||
        'conversationId' in payload ||
        'toolCall' in payload ||
        'workspacePaths' in payload),
  );
  const isClaude = Boolean(
    !isAntigravity &&
      ((payload &&
        ('hook_event_name' in payload || 'tool_response' in payload || 'prompt_id' in payload)) ||
        process.env.CLAUDECODE === '1' ||
        process.env.CLAUDE_PROJECT_DIR),
  );
  const eventName = String(payload?.hookEventName || payload?.hook_event_name || '');

  if (!args.has('--force') && shouldSkipFromPayload(payload, eventName)) {
    emitOutput({ isAntigravity, isClaude, eventName, didSync: false, error: null });
    return;
  }

  const { didSync, error } = syncIfNeeded(args.has('--force'));
  emitOutput({ isAntigravity, isClaude, eventName, didSync, error });
}

try {
  main();
} catch (err) {
  appendLog(`fatal: ${err?.stack || err}`);
  process.stdout.write('{}\n');
}
