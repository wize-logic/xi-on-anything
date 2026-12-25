// "Update game": an account's game files brought up to date from PlayOnline when the player asks
// (gameupdate.rs). What the desktop page (main.js) and the phone page (mobile.js) share: which
// accounts may do it, and the question asked first.

// a named private server ships its own client, which PlayOnline's files would break
const ownClient = (a) => !!a.profile && a.profile !== "none";
const canUpdateGame = (a) => !!a && !!PROV.kind && !ownClient(a);

// `c`: game_update_check's answer. `others`: the other accounts that play the same install.
function updateQuestion(a, c, others) {
  const text = [`Update the game files from ${c.installed || "an unknown version"} to ${c.newest}? The files come from PlayOnline.`];
  if (others.length) text.push(`This also updates the game for ${others.map(label).join(", ")}.`);
  if ([a, ...others].some((x) => !isProv(x))) text.push("A private server may need the version you have now. An update can't be undone.");
  if (!c.known) text.push(`This launcher does not know version ${c.newest} yet. The game may not start until the launcher is updated.`);
  return text.map(t).join("\n\n");
}
