import {readFile} from 'node:fs/promises';

// The project has one canonical Version property. Reject ambiguous properties
// instead of guessing from a UI string or an old generated bundle.
export async function communityVersion(project=new URL('../../src/MagicCommunity/MagicCommunity.csproj',import.meta.url)) {
  const xml=(await readFile(project,'utf8')).replace(/<!--[\s\S]*?-->/g,'');
  const values=[...xml.matchAll(/<Version(?:\s[^>]*)?>([^<]*)<\/Version\s*>/g)].map(match=>match[1].trim());
  const valid=/^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*))?(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?(?:\+[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?$/;
  if(values.length!==1||values[0].length>128||!valid.test(values[0]))throw new Error('Expected one canonical product Version in MagicCommunity.csproj.');
  return values[0];
}
