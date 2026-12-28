// The same actual broker entry points run against current and frozen r5 source.
import {pathToFileURL} from 'node:url';
import {PassThrough} from 'node:stream';
import {EventEmitter} from 'node:events';
const {TopDropBroker}=await import(pathToFileURL(process.argv[2]));
const frozen=process.argv[3]==='frozen';
class Response extends EventEmitter {
  destroyed=false;headersSent=false;
  writeHead(status){this.status=status;this.headersSent=true;}
  write(){}
  end(value){this.body=value;}
  destroy(){if(!this.destroyed){this.destroyed=true;this.emit('close');}}
}
let now=1000;
const expired=new TopDropBroker(auth=>auth==='Bearer synthetic'?'owner':null,{now:()=>now});
expired.phone={auth:'Bearer synthetic',owner:'owner',res:new Response(),lastAck:now,acknowledged:true};
now+=35000;const expiredReady=expired.view().ready;expired.phone=null;expired.close();
let current='old';const broker=new TopDropBroker(auth=>auth==='Bearer '+current?current:null);
const req=new PassThrough();req.url='/v3/topdrop/link';req.method='POST';req.headers={authorization:'Bearer old'};
const response=new Response(),pending=broker.handle(req,response);req.write('{"heartbeat":');
current='new';const newResponse=new Response();
const newer={owner:'new',auth:'Bearer new',res:newResponse,lastAck:Date.now(),acknowledged:true};broker.phone=newer;
broker.job={id:'00112233-4455-6677-8899-aabbccddeeff',owner:'new',auth:'Bearer new',state:'committed',files:[],streams:new Set()};
req.end('1}');await pending;
const newerDestroyed=newResponse.destroyed,newerJobFailed=broker.job.state==='failed';
response.destroy();broker.phone=null;broker.job=null;broker.close();
const allPass=frozen?expiredReady&&newerDestroyed&&newerJobFailed:!expiredReady&&!newerDestroyed&&!newerJobFailed&&response.status===401;
console.log(JSON.stringify({source:frozen?'frozen-r5':'current',allPass,expiredReady,newerDestroyed,newerJobFailed,productBuilt:false,realPhoneAccessed:false}));
if(!allPass)process.exitCode=1;
