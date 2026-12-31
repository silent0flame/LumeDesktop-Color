import {createBrowserHarness,createFixturePage} from './component-settings-browser.mjs';
import test from 'node:test';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import path from 'node:path';

test('verse release surfaces, account availability and settings across languages', {
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:90000,
},async()=>{
  const harness=await createBrowserHarness(fileURLToPath(new URL('../../../build-artifacts/verse-ui/',import.meta.url)));
  try {
    for (const [width,height,language,style] of [[1536,864,'zh-CN','岸线'],[1280,720,'en','Shoreline'],[680,864,'zh-TW','岸線']]){
      const {page,context,report}=await createFixturePage(harness,{width,height});
      try {
        page.setDefaultTimeout(5000);
        const screenshot=async name=>{
          await page.clock.runFor(1000);
          await page.evaluate(()=>document.fonts.ready);
          if(process.env.VERSE_CAPTURE==='1')await page.screenshot({path:path.join(harness.output,language+'-'+name+'.png'),animations:'disabled'});
        };
        assert.equal(await page.title(),'verse');
        assert.equal(await page.locator('[data-titlebar-music]').count(),0,'system media only');
        await page.evaluate(language=>{
          const fixture=window.componentFixture;
          const settings=fixture.received.find(event=>event.type==='app-settings-state');
          fixture.receive({...settings,revision:15,language});
        },language);
        await screenshot('home');
        await page.evaluate(()=>componentFixture.navigate('applicationSettings','about'));
        await screenshot('about');
        assert.equal(await page.locator('.application-settings__brand-name').innerText(),'verse');
        assert.match(await page.locator('.application-settings__version').innerText(),/0\.0\.1/);
        assert.ok(await page.locator('.application-settings__logo .verse-logo').evaluate(el=>el.complete && el.naturalWidth===256));
        assert.equal(await page.locator('[data-settings-action="checkUpdate"]').isVisible(),false);
        assert.equal(await page.locator('[data-update-progress]').isVisible(),false);
        assert.equal(await page.locator('[data-settings-panel="about"]').evaluate(p=>p.scrollWidth<=p.clientWidth),true);
        await page.locator('[data-settings-legal]').evaluate(el=>el.click());
        await page.locator('[data-settings-legal-text]:not([hidden])').waitFor({state:'attached'});
        assert.match(await page.locator('[data-settings-legal-text]').textContent(),/verse\.exe/);
        await page.evaluate(()=>componentFixture.navigate('applicationSettings','user'));
        await screenshot('account');
        assert.equal(await page.locator('[data-account-action="login"]').isVisible(),false);
        assert.match(await page.locator('[data-account-status]').textContent(),/verse 0\.0\.1/);
        await page.evaluate(()=>componentFixture.navigate('clock'));
        await screenshot('clock');
        assert.ok((await page.locator('[data-select-value="mond"]').first().textContent()).includes(style));
        assert.deepEqual(report.errors,[]);
        assert.deepEqual(report.httpErrors,[]);
        assert.deepEqual(report.consoleErrors,[]);
        assert.deepEqual(report.remoteRequests,[]);
      } finally {await context.close();}
    }
  } finally {await harness.close();}
});
