import Model
/- Random programs: how many does the checker accept, and does any accepted one go wrong? -/
namespace Gijk
abbrev R := StateM UInt64
instance : Inhabited Stmt := ⟨.skip⟩
instance {α} [Inhabited α] : Inhabited (R α) := ⟨pure default⟩
def rnd (n : Nat) : R Nat := do
  let mut s ← get
  s := s ^^^ (s <<< 13); s := s ^^^ (s >>> 7); s := s ^^^ (s <<< 17)
  set s; return (s >>> 11).toNat % n
def pick (xs : List α) (d : α) : R α := do return xs.getD (← rnd xs.length) d
def genSym (nreg d : Nat) : R Sym :=
  pick ((.heap :: (List.range d).map .loc) ++ (List.range nreg).map .reg ++ (List.range d).map .loc) .heap
/- Statements are drawn at random and kept when the checker accepts them, so that programs get deep.
   With chance 1/`wild` a rejected statement is kept anyway, which gives rejected programs too. -/
partial def gen (R0 : Rules) (P : List Fn) (nreg wild : Nat) : Nat → Nat → St → R (Stmt × St)
  | 0, _, S => return (.skip, S)
  | sz+1, d, S => do
    let vs := S.s.map (·.1); let ws := S.w.map (·.1)
    let mut out := (Stmt.skip, S)
    for _ in [0:7] do
      let x ← rnd 8
      let y ← pick vs 0
      let z ← pick vs 1
      let u ← pick ws 0
      let a ← match ← rnd 18 with
        | 0 | 1 => do pure (Stmt.new x (← genSym nreg d))
        | 2 => do pure (.copy x y (← genSym nreg d))
        | 3 => do pure (.copyV x u (← genSym nreg d))
        | 4 => pure (.move x y)
        | 5 | 6 => pure (.append y z)
        | 7 => pure (.pop x y)
        | 8 => pure (.use y)
        | 9 => pure (.view (x % 4) y)
        | 10 => pure (.useV u)
        | 11 | 12 => do pure (.region (← gen R0 P nreg wild (sz/3+1) (d+1) S).1)
        | 13 => do pure (.loop (← gen R0 P nreg wild (sz/3) d S).1)
        | 14 => do pure (.ite (← gen R0 P nreg wild (sz/3) d S).1 (← gen R0 P nreg wild (sz/3) d S).1)
        | 15 => do pure (.reset (← rnd (d+1)))
        | _ => do
          if P.length < 2 then pure (.use y) else
          let f := 1 + (← rnd (P.length - 1))
          let g := P.getD f ⟨0,0,0,0,.skip,.none⟩
          let mut l := vs.eraseDups
          let mut bs := []; let mut is := []
          for _ in List.range g.nby do
            let b ← pick l 0; bs := bs ++ [b]; l := l.filter (· != b)
          for _ in List.range g.nin do
            let b ← pick l 0; is := is ++ [b]; l := l.filter (· != b)
          let vw ← (List.range g.nvw).mapM fun _ => pick ws 0
          let rg ← (List.range g.nreg).mapM fun _ => genSym nreg d
          pure (.call f bs is vw rg x)
      match check R0 P nreg d S a with
      | some S' => out := (a, S'); break
      | none => if (← rnd wild) = 0 then out := (a, S); break
    let (b, S2) ← gen R0 P nreg wild sz d out.2
    return (.seq out.1 b, S2)
def genProg (R0 : Rules) (wild : Nat) : R (List Fn) := do
  let mut hd : List Fn := [⟨0,0,0,0,.skip,.none⟩]
  for _ in [0,1] do
    let nby ← rnd 3; let nin ← rnd 3; let nvw ← rnd 2; let nreg ← rnd 2
    let r ← match ← rnd 4 with
      | 0 => pure Ret.none
      | 1 => pure (if nvw = 1 then .view 0 0 else .none)
      | _ => do pure (.own (← rnd 7) (← pick ([.heap] ++ (if nin > 0 then [.dest] else []) ++
          (if nby > 0 then [.arg 0] else []) ++ (if nreg > 0 then [.reg 0, .reg 0] else [])) .heap))
    hd := hd ++ [⟨nby, nin, nvw, nreg, .skip, r⟩]
  let mut out := []
  for f in hd do
    let main := out.isEmpty
    let mut g := f
    for _ in [0:12] do
      let (b, _) ← gen R0 hd f.nreg wild (if main then 9 else 3) 0 (startSt f)
      g := { f with body := b }
      if checkFn R0 hd g then break
    out := out ++ [g]
  return out
def fuzzMain (args : List String) : IO Unit := do
  let n := (args.head?.bind (·.toNat?)).getD 1000
  let mut s : UInt64 := 88172645463325252 + 7919 * ((args.getD 1 "0").toNat?.getD 0).toUInt64
  let mut acc := 0; let mut accBad := 0; let mut rejBad := 0; let mut fin := 0
  let mut accV8 := 0; let mut v8Bad := 0; let mut runs := 0
  let old : Rules := ⟨false,false,false,false⟩
  for i in [0:n] do
    let (p, s') := (genProg (if i % 2 = 0 then newRules else old) (if i % 4 < 2 then 1000000 else 12)).run s; s := s'
    let ok := checkProg newRules p; let okOld := checkProg old p
    let mut b := false; let mut f := false
    for k in [0:8] do
      let orc := (List.range 40).map fun i => ((s.toNat / (k+1)) / 2^(i % 60)) % 2 != 0
      runs := runs + 1
      match run p 40 orc with | .bad => b := true | .ok .. => f := true | _ => pure ()
    if ok then acc := acc+1
    if ok && b then accBad := accBad+1
    if ok && f then fin := fin+1
    if !ok && b then rejBad := rejBad+1
    if okOld then accV8 := accV8+1
    if okOld && b then v8Bad := v8Bad+1
  IO.println s!"programs {n}, runs {runs}\nnew rules: accepted {acc} (finished {fin}), accepted and touched freed memory {accBad}; rejected and really unsafe {rejBad}\nrules without the four additions: accepted {accV8}, accepted and touched freed memory {v8Bad}"
end Gijk
def main := Gijk.fuzzMain
