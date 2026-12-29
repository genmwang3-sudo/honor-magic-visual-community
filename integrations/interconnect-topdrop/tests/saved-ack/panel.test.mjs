import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
const source=fs.readFileSync(new URL('../../receiver/panel/panel.js',import.meta.url),'utf8');
const start=source.indexOf('function renderFiles()'),end=source.indexOf('\nfunction ',start+1);
assert.ok(start>=0&&end>start);
const actual=source.slice(start,end);
function render(files){
  let rendered;
  const context=vm.createContext({state:{paired:true,files},direction:'all',uploading:false,
    countSize:n=>n,stamp:n=>n,historyClear:()=>'',historyRow:()=>'',icon:()=>'',text:value=>String(value),
    escape:value=>String(value),row:value=>value,table:(_labels,content)=>content,tabs:()=>'',toolbar:value=>value,
    empty:()=>'',footer:value=>String(value),button:()=>'',setView:value=>{rendered=value;}});
  vm.runInContext(actual+'\nrenderFiles();',context);return rendered;
}
test('actual panel render prioritizes unknown outcome over a stale complete status',()=>{
  const rendered=render([{name:'owned',direction:'outgoing',id:'fixture',status:'complete',outcome:'unknown',bytes:1,offset:1,at:0,
    batchOutcome:'unknown',batchMessage:'1 个文件保存确认未知；请先在手机核对'}]);
  assert.match(rendered,/保存确认未知/);assert.match(rendered,/data-status="confirmation_unknown"/);assert.doesNotMatch(rendered,/data-status="complete"|已接收|未保存|待继续|undefined/);
});
test('actual panel displays confirmed and untouched partial outcomes with the batch message',()=>{
  const rendered=render([{name:'one',direction:'outgoing',id:'1',status:'complete',outcome:'confirmed',bytes:1,offset:1,at:0,batchOutcome:'partial',batchMessage:'已确认保存 1/2 个文件 · 1 个文件未保存'},
    {name:'two',direction:'outgoing',id:'2',status:'not_saved',outcome:'not_saved',bytes:1,offset:0,at:0}]);
  assert.match(rendered,/已接收/);assert.match(rendered,/未保存/);assert.match(rendered,/已确认保存 1\/2/);assert.doesNotMatch(rendered,/undefined/);
});
