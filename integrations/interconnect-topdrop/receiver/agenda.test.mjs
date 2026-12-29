import test from 'node:test';import assert from 'node:assert/strict';
import vm from 'node:vm';
import {buildAgenda,itemsForDate,categoryForCalendar,renderAgenda} from './agenda.mjs';
const event=(patch={})=>({calendarId:'1',eventId:'7',title:'Synthetic',location:'Room',beginEpochMs:Date.parse('2026-11-04T23:30:00+08:00'),endEpochMs:Date.parse('2026-11-05T00:30:00+08:00'),allDay:false,...patch});
function state(events){return {receivedAtEpochMs:Date.now(),snapshot:{sourceId:'test',sequence:1,window:{timeZone:'Asia/Singapore',startDate:'2026-11-01',endDateExclusive:'2026-12-01'},calendars:[{id:'1',displayName:'课程表'},{id:'2',displayName:'local account'}],instances:events}};}
test('calendar categories use explicit source evidence, never titles or all-day as urgency',()=>{
 assert.equal(categoryForCalendar('课程表'),'courses');assert.equal(categoryForCalendar('oplus_new_birthday_default_calendar'),'anniversary');assert.equal(categoryForCalendar('local account'),'personal');assert.equal(categoryForCalendar('Unknown'),'other');
 const a=buildAgenda(state([event({title:'紧急！！'})]));assert.equal(a.items[0].priority,undefined);assert.equal(a.items[0].done,undefined);assert.equal(a.items[0].readOnly,true);
});
test('dated projection preserves cross-midnight and exclusive all-day end without daily todo duplication',()=>{
 const a=buildAgenda(state([event(),event({calendarId:'2',eventId:'8',allDay:true,startDate:'2026-11-04',endDateExclusive:'2026-11-06',beginEpochMs:Date.parse('2026-11-04'),endEpochMs:Date.parse('2026-11-06')})]));
 assert.equal(a.items.length,2);assert.equal(itemsForDate(a,'2026-11-04').length,2);assert.equal(itemsForDate(a,'2026-11-05').length,2);assert.equal(itemsForDate(a,'2026-11-06').length,0);assert.ok(a.items.every(e=>e.date));
 const midnight=buildAgenda(state([event({endEpochMs:Date.parse('2026-11-05T00:00:00+08:00')})]));assert.equal(itemsForDate(midnight,'2026-11-05').length,0);
});
test('external calendar text cannot break out of JSON or inject an executable script',()=>{
 const html=renderAgenda(state([event({title:'</script><script>alert(1)</script>'})]));assert.ok(!html.includes('</script><script>alert(1)'));assert.ok(html.includes('\\u003c/script\\u003e'));assert.ok(html.includes("default-src 'none'"));
});
test('generated browser script parses and embedded JSON remains valid',()=>{
 const html=renderAgenda(state([event({title:'Quote " and newline\n and slash \\'})]));
 for(const match of html.matchAll(/<script\b([^>]*)>([\s\S]*?)<\/script>/g)){if(match[1].includes('application/json'))assert.equal(JSON.parse(match[2]).items.length,1);else assert.doesNotThrow(()=>new vm.Script(match[2]));}
});
