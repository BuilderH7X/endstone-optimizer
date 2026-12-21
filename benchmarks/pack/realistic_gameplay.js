import { ItemStack, system, world } from "@minecraft/server";
import { channel } from "./config.js";

// Realistic gameplay behavior-pack workload:
// - Uses ONLY valid dimension lookups (no deliberate missing-dimension exception throws)
// - Bounded radius entity queries around active area
// - Occasional block & topmost-block inspection
// - Dynamic property reads with periodic writes (no delete-every-iteration thrash)
// - Item checks without hot exception paths

let timer;
let generation = 0;
let calls = 0;
let results = 0;
let failures = 0;
let checksum = 0;
const validDims = ["overworld", "nether", "the_end"];
const add = (value, index) => {
    results++;
    checksum = (checksum + Math.imul(index + 1, value)) >>> 0;
};

function tickWork(index) {
    const step = index % 6;
    if (step === 0) {
        const d = world.getDimension(validDims[index % 3]);
        add(d.id.length, index);
    } else if (step === 1) {
        const d = world.getDimension("overworld");
        const actors = d.getEntities({
            type: "minecraft:chicken",
            location: { x: 0, y: 64, z: 0 },
            maxDistance: 48,
        });
        add(actors.length + 1, index);
    } else if (step === 2) {
        const d = world.getDimension("overworld");
        const x = (index % 16) - 8;
        const z = ((index >> 4) % 16) - 8;
        const top = d.getTopmostBlock({ x, z });
        if (top) {
            const b = d.getBlock(top.location);
            add(b ? b.typeId.length : 1, index);
        } else {
            add(1, index);
        }
    } else if (step === 3) {
        const key = "eo_real_" + channel;
        const cur = world.getDynamicProperty(key);
        if (index % 30 === 0 || cur === undefined) {
            world.setDynamicProperty(key, index);
            add(index % 97 + 1, index);
        } else {
            add((typeof cur === "number" ? cur : 0) % 97 + 1, index);
        }
    } else if (step === 4) {
        const item = new ItemStack("minecraft:cooked_beef", (index % 16) + 1);
        const dur = item.getComponent("minecraft:food");
        add(dur ? item.amount + 1 : item.amount, index);
    } else {
        const d = world.getDimension("overworld");
        const players = d.getPlayers({ location: { x: 0, y: 64, z: 0 }, maxDistance: 64 });
        add(players.length + 1, index);
    }
}

let pending = 0;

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
    if (!Number.isInteger(budget) || budget < 1 || budget > 64 ||
        !Number.isInteger(ticks) || ticks < 1 || ticks > 76000) return;
    calls = results = failures = checksum = pending = 0;
    const current = ++generation;
    emit("started");
    timer = system.runInterval(() => {
        for (let i = 0; i < budget; i++) {
            const index = calls++;
            try {
                tickWork(index);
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
