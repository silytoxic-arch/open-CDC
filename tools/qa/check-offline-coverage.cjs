// Run after the clock topology self-test with --screenshot <directory>/test.png.
// Usage: node tools/qa/check-offline-coverage.cjs <directory>
const {chromium}=require(process.env.OPENCDC_PLAYWRIGHT_MODULE || 'playwright');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {pathToFileURL}=require('node:url');
(async()=>{
 const root=path.resolve(process.argv[2] || '.');
 const browser=await chromium.launch({headless:true,...(process.env.OPENCDC_CHROME ? {executablePath:process.env.OPENCDC_CHROME} : {})});
 try{
 const context=await browser.newContext({acceptDownloads:true,viewport:{width:1100,height:850}});
 const page=await context.newPage();
 const errors=[];
 page.on('pageerror',e=>errors.push(e.message));
 await page.goto(pathToFileURL(path.join(root,'test-verdict-index.html')).href);
 assert.match(await page.locator('#analysis-origin').innerText(),/Board <A> & Rev 1/);
 assert.match(await page.locator('#analysis-origin').innerText(),/Top bridge_top/);
 assert.match(await page.locator('#analysis-origin').innerText(),/2026-01-02T03:04:05Z/);
 await page.screenshot({path:path.join(root,'origin-header.png')});
 assert.equal(await page.locator('.project-coverage-summary').count(),1);
 assert.equal(await page.locator('section[id^="page-"] svg>.project-coverage-notice').count(),2);
 assert.match(await page.locator('.project-coverage-summary').innerText(),/Unsupported RTL items \(1\)/);
 async function fits(selector,onPage=page){
   assert(await onPage.locator(selector).evaluate(svg=>{
     const note=svg.querySelector('.project-coverage-notice');
     if(!note) return false;
     const box=note.getBBox();
     const matrix=note.transform.baseVal.consolidate()?.matrix;
     const top=box.y+(matrix?.f||0), bottom=top+box.height;
     const view=svg.viewBox.baseVal;
     return top>=view.y&&bottom<=view.y+view.height&&box.x>=view.x&&box.x+box.width<=view.x+view.width;
   }),selector+' coverage outside viewport');
 }
 await fits('#page-1 svg');await fits('#page-2 svg');
 const compare=page.locator('button[data-reverse]').first();
 await compare.click();
 await page.locator('#direction-comparison').waitFor({state:'visible'});
 assert.equal(await page.locator('#comparison-drawing .project-coverage-notice').count(),1);
 assert.equal(await page.locator('#comparison-drawing polygon').count(),2);
 await fits('#comparison-drawing svg');
 async function download(button,name){
   const event=page.waitForEvent('download');
   await button.click();
   const file=await event;
   await file.saveAs(path.join(root,name));
   const bytes=fs.readFileSync(path.join(root,name),'utf8');
   assert.equal((bytes.match(/class="project-coverage-notice"/g)||[]).length,1);
   assert(bytes.includes('Unsupported RTL items (1)'));
   assert(bytes.includes('Board &lt;A&gt; &amp; Rev 1'));
   assert(bytes.includes('2026-01-02T03:04:05Z'));
   assert.equal((bytes.match(/<polygon/g)||[]).length,name==='comparison.svg'?2:1);
   const check=await context.newPage();
   await check.goto(pathToFileURL(path.join(root,name)).href);
   await fits('svg',check);
   await check.close();
 }
 await page.locator('#direction-comparison').screenshot({path:path.join(root,'comparison.png')});
 await page.setViewportSize({width:390,height:800});
 await page.locator('#direction-comparison .flow-size').click();
 await fits('#comparison-drawing svg');
 await page.locator('#direction-comparison .flow-size').click();
 await page.setViewportSize({width:1100,height:850});
 await download(page.locator('#save-comparison'),'comparison.svg');
 await page.locator('#close-comparison').click();
 const single=page.locator('button[data-direction]:not([data-reverse])').last();
 await download(single,'direction.svg');
 await page.locator('#direction-search').fill('no matching clock');
 assert.equal(await page.locator('.project-coverage-summary').count(),1);
 await page.locator('#direction-verdict').selectOption('review');
 assert.equal(await page.locator('.project-coverage-summary').count(),1);
 await page.emulateMedia({media:'print'});
 assert(await page.locator('#analysis-origin').isVisible());
 assert.equal(await page.locator('section[id^="page-"] .project-coverage-notice').count(),2);
 await page.goto(pathToFileURL(path.join(root,'test-all-flows.html')).href);
 assert.equal(await page.locator('.project-coverage-summary,.project-coverage-notice').count(),0);
 assert.deepEqual(errors,[]);
 console.log('Passed two-page coverage, comparison, both SVG downloads, viewport bounds, filter retention, print and complete-report controls.');
 await context.close();
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
