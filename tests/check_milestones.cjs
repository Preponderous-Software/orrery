// The arcade milestones the browser page announces (web/shell.html): each at its
// moment, not before, and once. Runs the page's own block under Node.
const assert = require('assert');
const fs = require('fs');
const path = require('path');

const page = fs.readFileSync(path.join(__dirname, '..', 'web', 'shell.html'), 'utf8');
const block = page.split('// BEGIN milestones')[1].split('// END milestones')[0];

function load(bench) {
  const sent = [];
  const window = { dispatchEvent: (e) => sent.push(e.detail), StrataBench: { requested: !!bench } };
  class CustomEvent { constructor(type, init) { assert.strictEqual(type, 'arcade:reached'); this.detail = init.detail; } }
  const milestones = new Function('window', 'StrataBench', 'CustomEvent', block + '; return milestones;')(
    window, window.StrataBench, CustomEvent);
  return { sent, milestones };
}

const idle = { focus: 3, ship: false, landed: -1, mission: '', missionComplete: false };
const { sent, milestones } = load();
const step = (change, expected) => {
  milestones({ ...idle, ...change });
  assert.deepStrictEqual(sent.splice(0), expected, JSON.stringify(change));
};
step({}, []);
step({ focus: 6 }, ['picked-body']);
step({ focus: 7 }, []);
step({ ship: true }, ['boarded-ship']);
step({ ship: true, landed: 4 }, ['landed-ship']);
step({ ship: true, mission: 'moon-run' }, ['started-mission']);
step({ ship: true, mission: 'moon-run', missionComplete: true }, ['finished-mission']);
step({ ship: true, mission: 'moon-run', missionComplete: true }, []);

// Boarding or a mission moving the focus is not the player picking a body.
const flown = load();
flown.milestones(idle);
flown.milestones({ ...idle, focus: 9, ship: true, mission: 'moon-run' });
assert.ok(!flown.sent.includes('picked-body'));

// The ?bench run drives itself, and a status without these fields is harmless.
const bench = load(true);
bench.milestones({ ...idle, ship: true });
assert.deepStrictEqual(bench.sent, []);
load().milestones(undefined);

console.log('ok   arcade milestones');
