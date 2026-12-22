import { ItemStack, system, world } from "@minecraft/server";
import { channel, mode } from "./config.js";

// Phase 11 isolated Script API operation benchmarks.
// STRICTLY exception-free: no deliberate missing-dimension throws.
// Each mode isolates a single engine boundary so exclusive cost per 1,000 calls
// and on-CPU leaf breakdowns can be attributed cleanly.

let timer;
let generation = 0;
let calls = 0;
let results = 0;
let failures = 0;
let checksum = 0;
let pending = 0;

const validDims = ["overworld", "nether", "the_end"];
const add = (value, index) => {
    results++;
    checksum = (checksum + Math.imul(index + 1, value)) >>> 0;
};

let cachedChickens = null;
let cachedRefreshTick = -1000;
let redstoneToggle = false;
let redstoneReady = false;

function ensureRedstoneRig() {
    if (redstoneReady) return;
    const d = world.getDimension("overworld");
    // Build a small deterministic redstone line + torches + repeaters inside the ticking area (chunk 0,0)
    try {
        for (let x = 2; x <= 14; x++) {
            d.runCommand(`setblock ${x} 100 2 stone`);
            if (x === 2) {
                d.runCommand(`setblock ${x} 101 2 redstone_block`);
            } else if (x % 4 === 0 && x < 14) {
                d.runCommand(`setblock ${x} 101 2 unpowered_repeater`);
            } else if (x === 14) {
                d.runCommand(`setblock ${x} 101 2 redstone_lamp`);
            } else {
                d.runCommand(`setblock ${x} 101 2 redstone_wire`);
            }
        }
        redstoneReady = true;
    } catch (e) {
        // Retry on next tick if chunk isn't settled yet
    }
}

function runOp(index) {
    if (mode === "op-dimension-valid") {
        const d = world.getDimension(validDims[index % 3]);
        add(d.id.length, index);
    } else if (mode === "op-entity-query") {
        const d = world.getDimension("overworld");
        const actors = d.getEntities({ type: "minecraft:chicken" });
        add(actors.length + 1, index);
    } else if (mode === "op-player-query") {
        const allP = world.getAllPlayers();
        const dimP = world.getDimension("overworld").getPlayers();
        add(allP.length + dimP.length + 1, index);
    } else if (mode === "op-block-query") {
        const d = world.getDimension("overworld");
        const x = (index % 16) - 8;
        const z = ((index >> 4) % 16) - 8;
        const top = d.getTopmostBlock({ x, z });
        const b = top ? d.getBlock(top.location) : undefined;
        add(b ? b.typeId.length : 1, index);
    } else if (mode === "op-component-query") {
        const item = new ItemStack("minecraft:diamond_sword", 1);
        const dur = item.getComponent("minecraft:durability");
        let extra = 0;
        if (cachedChickens === null || system.currentTick - cachedRefreshTick >= 20) {
            cachedChickens = world.getDimension("overworld").getEntities({ type: "minecraft:chicken" });
            cachedRefreshTick = system.currentTick;
        }
        if (cachedChickens.length > 0) {
            const target = cachedChickens[index % cachedChickens.length];
            if (target.isValid) {
                const hp = target.getComponent("minecraft:health");
                extra = hp ? Math.floor(hp.currentValue) : 0;
            }
        }
        add((dur ? dur.maxDurability : 1) + extra, index);
    } else if (mode === "op-redstone") {
        ensureRedstoneRig();
        const d = world.getDimension("overworld");
        // Toggle redstone power source block periodically inside the tick budget
        // to drive real CircuitSceneGraph::update and block updates without
        // flooding the command queue.
        if (index % 4 === 0) {
            redstoneToggle = !redstoneToggle;
            const bx = 2;
            const bz = 2;
            const b = d.getBlock({ x: bx, y: 101, z: bz });
            if (b) {
                b.setType(redstoneToggle ? "minecraft:redstone_block" : "minecraft:air");
            }
            const b2 = d.getBlock({ x: 6, y: 101, z: bz });
            if (b2) {
                add(b2.typeId.length + (redstoneToggle ? 1 : 0), index);
            } else {
                add(1, index);
            }
        } else {
            const b = d.getBlock({ x: 14, y: 101, z: 2 });
            add(b ? b.typeId.length : 1, index);
        }
    } else {
        throw Error("Unknown isolated op mode: " + mode);
    }
}

function emit(state) {
    console.warn(["EO_BENCH", channel, state, calls, results, failures, checksum, 0, pending].join(" "));
}

function stop(state) {
    if (timer !== undefined) system.clearRun(timer);
    timer = undefined;
    emit(state);
    generation++;
}

system.afterEvents.scriptEventReceive.subscribe(({ id, message, sourceType }) => {
    if (id !== "eobench:" + channel || sourceType !== "Server") return;
    const [verb, budgetText, ticksText] = message.trim().split(/ +/);
    if (verb === "stop") stop("stopped");
    if (verb === "mark" && timer !== undefined) emit("marked");
    if (verb !== "start" || timer !== undefined) return;
    const budget = Number(budgetText);
    let ticks = Number(ticksText);
    if (!Number.isInteger(budget) || budget < 1 || budget > 256 ||
        !Number.isInteger(ticks) || ticks < 1 || ticks > 76000) return;
    calls = results = failures = checksum = pending = 0;
    const current = ++generation;
    emit("started");
    timer = system.runInterval(() => {
        for (let i = 0; i < budget; i++) {
            const index = calls++;
            try {
                runOp(index);
            } catch (error) {
                if (++failures === 1) console.warn(channel + " " + error);
            }
        }
        if (--ticks === 0) {
            system.clearRun(timer);
            system.runTimeout(() => {
                if (generation === current) stop("expired");
            }, 2);
        }
    });
});
