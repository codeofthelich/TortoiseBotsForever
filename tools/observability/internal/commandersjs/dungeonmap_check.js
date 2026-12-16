"use strict";
// dungeonmap_check.js: the generated dungeon index, floor choice and image projection.
const assert = require("node:assert");
const path = require("node:path");
const DungeonMap = require(path.join(__dirname, "../../web/static/js/dungeonmap.js"));

const index = DungeonMap.parse({
  version: 1,
  dungeons: [
    {
      map: 70, name: "Uldaman", floors: [
        { floor: 1, image: "70_1.webp", width: 1002, height: 668, loc_left: 645.12, loc_right: -248.55, loc_top: 204.31, loc_bottom: -391.47, z_min: null, z_max: null },
      ],
    },
    {
      map: 230, name: "Blackrock Depths", floors: [
        { floor: 1, image: "230_1.webp", width: 1000, height: 600, loc_left: 10, loc_right: -20, loc_top: 30, loc_bottom: -10, z_min: -200, z_max: -100 },
        { floor: 2, image: "230_2.webp", width: 1000, height: 600, loc_left: 10, loc_right: -20, loc_top: 30, loc_bottom: -10, z_min: -100, z_max: 0 },
      ],
    },
    { map: 1, name: "Bad", floors: [{ floor: 1, image: "bad.webp", width: 100, height: 100, loc_left: 0, loc_right: 1, loc_top: 0, loc_bottom: 1 }] },
  ],
});

assert.strictEqual(index.dungeons.length, 2, "a floor with an inverted rectangle is dropped");
assert.strictEqual(DungeonMap.forMap(index, 70).name, "Uldaman");
assert.strictEqual(DungeonMap.forMap(index, 230).floors.length, 2);
assert.strictEqual(DungeonMap.forMap(index, 999), null, "unknown map");

const brd = DungeonMap.forMap(index, 230);
assert.strictEqual(DungeonMap.floorAt(brd, -150).floor, 1, "z band 1");
assert.strictEqual(DungeonMap.floorAt(brd, -50).floor, 2, "z band 2");
assert.strictEqual(DungeonMap.floorAt(brd, -500).floor, 1, "nearest band below");
assert.strictEqual(DungeonMap.floorAt(brd, 100).floor, 2, "nearest band above");
assert.strictEqual(DungeonMap.floorAt(brd, -150, 2).floor, 2, "an explicit choice wins");
assert.strictEqual(DungeonMap.floorAt(DungeonMap.forMap(index, 70), -999).floor, 1, "no bands: the first floor");

const uld = DungeonMap.forMap(index, 70).floors[0];
const nw = DungeonMap.project(uld, uld.top, uld.left);
assert.ok(Math.abs(nw.x) < 1e-6 && Math.abs(nw.y) < 1e-6, "north-west is the top-left corner");
const se = DungeonMap.project(uld, uld.bottom, uld.right);
assert.ok(Math.abs(se.x - uld.width) < 1e-6 && Math.abs(se.y - uld.height) < 1e-6, "south-east is the bottom-right corner");
const mid = DungeonMap.project(uld, (uld.top + uld.bottom) / 2, (uld.left + uld.right) / 2);
assert.ok(Math.abs(mid.x - uld.width / 2) < 1e-6 && Math.abs(mid.y - uld.height / 2) < 1e-6, "the middle maps to the middle");

const outside = DungeonMap.dot(uld, { x: uld.top + 500, y: uld.left });
assert.strictEqual(outside.x, 0, "clamped at the left edge");
assert.strictEqual(outside.off, true, "and marked off the map");

const north = DungeonMap.facing(0), west = DungeonMap.facing(Math.PI / 2);
assert.ok(Math.abs(north.x) < 1e-9 && Math.abs(north.y + 1) < 1e-9, "0 faces north (up)");
assert.ok(Math.abs(west.x + 1) < 1e-9 && Math.abs(west.y) < 1e-9, "90 degrees faces west (left)");

assert.strictEqual(DungeonMap.imageURL(uld), "/forever-art/dungeons/70_1.webp");
assert.strictEqual(DungeonMap.parse("not json").dungeons.length, 0, "bad JSON answers empty");
assert.strictEqual(DungeonMap.parse({}).dungeons.length, 0, "no index answers empty");

console.log("dungeonmap_check.js ok");
