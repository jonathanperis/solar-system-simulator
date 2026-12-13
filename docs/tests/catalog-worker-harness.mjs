import {parentPort} from 'node:worker_threads';
import {readFile} from 'node:fs/promises';
globalThis.self=globalThis;
// A dedicated worker's location; catalog requests must stay on this origin.
globalThis.location=new URL('https://catalog.test/solar-system-simulator/_astro/catalog.worker.js');
globalThis.postMessage=message=>parentPort.postMessage(message);
// Count every catalog file request and aborted fetch so tests can prove routing, cache reuse, and abort behavior.
let fetches=[];
let abortedFiles=[];
// Optional synthetic in-memory fixtures (file -> { body, status }) for fast deterministic tests.
let fixtures=null;
// Optionally hold one file *before* returning (or after signal check if holdAfterCheck is true).
let held, holdAfterCheck=true, release=()=>{}, gate=Promise.resolve();
globalThis.fetch=async(url,{signal}={})=>{
  const file=new URL(url).pathname.split('/').at(-1);
  fetches.push(file);
  if(signal) signal.addEventListener('abort',()=>{abortedFiles.push(file);},{once:true});
  const waitGate=async()=>{
    parentPort.postMessage({harness:'holding',file});
    if(!holdAfterCheck && signal) {
      await new Promise((resolve,reject)=>{
        if(signal.aborted){reject(new DOMException('Aborted','AbortError'));return;}
        const onAbort=()=>reject(new DOMException('Aborted','AbortError'));
        signal.addEventListener('abort',onAbort,{once:true});
        gate.then(()=>{signal.removeEventListener('abort',onAbort);resolve();});
      });
    } else {
      await gate;
    }
  };
  if(fixtures && Object.hasOwn(fixtures, file)) {
    const entry=fixtures[file];
    if(file===held && !holdAfterCheck) await waitGate();
    signal?.throwIfAborted();
    if(file===held && holdAfterCheck) await waitGate();
    return new Response(entry.body ?? '', {status: entry.status ?? 200});
  }
  const data=await readFile(new URL(`../public/catalog/${file}`,import.meta.url));
  if(file===held && !holdAfterCheck) await waitGate();
  signal?.throwIfAborted();
  if(file===held && holdAfterCheck) await waitGate();
  return new Response(data);
};
await import('../src/lib/catalog.worker.ts');
parentPort.on('message',data=>{
  if(data?.harness==='fetches'){parentPort.postMessage({harness:'fetches',files:fetches});fetches=[];return;}
  if(data?.harness==='aborted'){parentPort.postMessage({harness:'aborted',files:abortedFiles});abortedFiles=[];return;}
  if(data?.harness==='fixtures'){fixtures=data.files;parentPort.postMessage({harness:'fixtures'});return;}
  if(data?.harness==='hold'){held=data.file;holdAfterCheck=data.afterCheck!==false;gate=new Promise(resolve=>{release=resolve;});return;}
  if(data?.harness==='release'){held=undefined;release();return;}
  if(data?.harness==='dispatch'){self.onmessage({data:data.payload,origin:data.origin ?? ''});return;}
  self.onmessage({data,origin:''});
});
parentPort.postMessage({ready:true});
