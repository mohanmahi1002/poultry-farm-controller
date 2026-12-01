# Fix 9 W3 — Website

Files: `code/1_WEBSITE_github_pages/web/{app.js,config.js,index.html,test/}`.

Set live mode default, explicit mock opt-in, CSP, epoch-seconds display, contract action/command names, role locking, versioned settings save, alarm acknowledge/mute, logs paging/export and board/GPIO page. Added status/settings fixtures and a static contract test.

Verification: Node syntax checks and `contract_static_test.js` 12/12. A browser/Playwright/jsdom environment was not available; visual/mobile/real backend paths remain partly verified. Setpoints still do not expose every contract E field.
