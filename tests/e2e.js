// End-to-end check of "Send to REAPER" against tests/mock_reaper_server.py, plus the plain dev server.
// Run from the repository root: node tests/e2e.js
const {chromium}=require('playwright')
const {spawn}=require('node:child_process')
;(async()=>{
const wait=ms=>new Promise(r=>setTimeout(r,ms))
const reaper=spawn('python3',['tests/mock_reaper_server.py','8731'],{stdio:'inherit'})
const plain=spawn('python3',['-m','http.server','8732','--bind','127.0.0.1','--directory','dist'],{stdio:'ignore'})
await wait(800)
const browser=await chromium.launch()
try{
  const page=await browser.newPage()
  const errors=[];page.on('pageerror',e=>errors.push(e.message))
  // In REAPER: kit loads from the flat file name and the button appears.
  await page.goto('http://127.0.0.1:8731/easy_midi.html')
  await page.waitForSelector('#reaper:not([hidden])')
  if(!await page.evaluate(()=>typeof acousticKit==='object'&&!!acousticKit['36']))throw Error('drum kit did not load from easy_midi_kit.js')
  await page.click('#reaper')
  await page.waitForFunction(()=>$('confirmation').textContent.startsWith('Inserted'))
  const message=await page.textContent('#confirmation')
  const inserted=eval(await (await fetch('http://127.0.0.1:8731/inserted')).text())
  const expected=await page.evaluate(()=>song().notes.length)
  console.log(message,'·',inserted.length,'notes inserted, editor has',expected)
  if(inserted.length!==expected||expected===0)throw Error('note count mismatch')
  // The default pattern: first note at tick 0, eighth notes = 480 PPQ in a 960 PPQ take.
  if(inserted[0][0]!==0||!inserted.some(n=>n[0]===480))throw Error('unexpected positions '+JSON.stringify(inserted.slice(0,4)))
  // Long pattern sent in several parts: fill 8 bars.
  await page.evaluate(()=>{for(let b=0;b<8;b++){if(b)change(1);for(let s=0;s<16;s++){mask=7n;duration(4);add(false)}}})
  const before=inserted.length
  await page.click('#reaper')
  await page.waitForFunction(()=>/Inserted \d+ notes/.test($('confirmation').textContent)&&!$('reaper').disabled)
  const after=eval(await (await fetch('http://127.0.0.1:8731/inserted')).text()).length-before
  const want=await page.evaluate(()=>song().notes.length)
  const parts=await page.evaluate(()=>reaperPayload().match(/.{1,900}/g).length)
  console.log('long pattern:',after,'of',want,'notes via',parts,'parts')
  if(after!==want||parts<2)throw Error('long pattern failed')
  // Outside REAPER the button stays hidden and the kit loads from kit/kit.js.
  const dev=await browser.newPage()
  dev.on('pageerror',e=>errors.push(e.message))
  await dev.goto('http://127.0.0.1:8732/')
  await wait(500)
  if(!await dev.evaluate(()=>$('reaper').hidden&&typeof acousticKit==='object'))throw Error('dev page shows REAPER button or lacks kit')
  if(errors.length)throw Error('page errors: '+errors.join('; '))
  await page.screenshot({path:'/tmp/reaper-page.png'})
  console.log('e2e passed')
}finally{await browser.close();reaper.kill();plain.kill()}
})().catch(e=>{console.error(e);process.exit(1)})
