import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const path = pathToFileURL(resolve(process.argv[2], 'src/lib/pogoBridge.js'));
const { getVerifiedPogoBridgePayload } = await import(path);
const payload = await getVerifiedPogoBridgePayload('observed-00');
process.stdout.write(Buffer.from(payload).toString('hex'));
