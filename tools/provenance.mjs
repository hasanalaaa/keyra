// Run after the release signer verifies every image and before creating the GitHub release.
import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { inventory, validatedRelease } from '../site/release.mjs';

const [dir, tag] = process.argv.slice(2);
const boards = JSON.parse(readFileSync(new URL('../firmware/boards/boards.json', import.meta.url)));
const commit = execFileSync('git', ['rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
const record = inventory(dir, tag, boards, commit);
writeFileSync(join(dir, 'provenance.json'), JSON.stringify(record, null, 2) + '\n', { flag: 'wx' });
validatedRelease(dir, tag, boards);
