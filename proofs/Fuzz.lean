import Model
/- Random programs: how many does the checker accept, and does any accepted one go wrong?
   With "print" as the first argument, they come out as Gijk source with the verdict of the model. tests/model_diff.py
   gives them to the compiler. Usage: fuzz [count] [seed], or fuzz print [count] [seed].

   The model can do three things that Gijk has no words for, so they are never made: moving a value out of an `inout`
   parameter, `x = x.pop()`, and passing "no region" as a region. -/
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
   With chance 1/`wild` a rejected statement is kept anyway, but only one, so that no other mistake hides it.
   The last part of the result says if there is one. -/
def never : Nat := 0
partial def gen (R0 : Rules) (P : List Fn) (nreg wild : Nat) (isIn : Nat → Bool) : Nat → Nat → St → R (Stmt × St × Bool)
  | 0, _, S => return (.skip, S, false)
  | sz+1, d, S => do
    let vs := S.s.map (·.1); let ws := S.w.map (·.1)
    let own := vs.filter fun x => !isIn x
    let spare := (own.head?).getD 6 -- never an `inout` parameter
    let mut out := (Stmt.skip, S, false)
    let sub (k d : Nat) := gen R0 P nreg wild isIn k d S
    for _ in [0:7] do
      let x ← rnd 8
      let y ← pick vs 0
      let z ← pick vs 1
      let u ← pick ws 0
      let m ← pick own spare -- a variable that can be given away
      let mut planted := false
      let a ← match ← rnd 24 with
        | 0 | 1 => do pure (Stmt.new x (← genSym nreg d))
        | 2 => do pure (.copy x y (← genSym nreg d))
        | 3 => do pure (.copyV x u (← genSym nreg d))
        | 4 => pure (.move x m)
        | 5 | 6 => pure (.append (if (← rnd 2) = 0 then y else z) m)
        | 7 => pure (if x = y then .use y else .pop x y)
        | 8 => pure (.use y)
        | 9 => pure (.view (x % 4) y)
        | 10 => pure (.useV u)
        | 11 | 12 => do
          let (b, _, e) ← sub (sz/3+1) (d+1)
          planted := e; pure (.region b)
        | 13 => do
          let (b, _, e) ← sub (sz/3) d
          planted := e; pure (.loop b)
        | 14 => do
          let (b, _, e) ← sub (sz/3) d
          let (c, _, e2) ← gen R0 P nreg (if e then never else wild) isIn (sz/3) d S
          planted := e || e2; pure (.ite b c)
        | 15 => do
          let k ← rnd (max d 1)
          if d = 0 then pure (.use y) else
          -- sometimes on purpose: a value of the innermost region, used after the reset of some region
          if (← rnd 2) = 0 || isIn x then pure (.reset k) else
          pure (.seq (.new x (.loc (d-1))) (.seq (.reset k) (.use x)))
        | 16 => pure (.drop m)
        | 18 => do pure (.both x m (← pick (own.filter (· != m)) spare))
        | 17 => pure (if nreg > 0 then .resetP 0 else .use y)
        | _ => do
          if P.length < 2 then pure (.use y) else
          let lend := (List.range d).map Sym.loc ++ (List.range nreg).map Sym.reg
          let f := 1 + (← rnd (P.length - 1))
          let g := P.getD f ⟨0,0,0,0,.skip,.none⟩
          if g.nreg > 0 && lend.isEmpty then pure (.use y) else
          let mut l := vs.eraseDups
          let mut bs := []; let mut is := []
          for _ in List.range g.nby do
            let b ← pick (l.filter fun x => !isIn x) spare; bs := bs ++ [b]; l := l.filter (· != b)
          for _ in List.range g.nin do
            let b ← pick l 0; is := is ++ [b]
            if wild = never || (← rnd 2) = 0 then l := l.filter (· != b) -- a mistake: the same variable twice
          let near := (S.w.filter fun e => is.any fun b => e.2 = .var b).map (·.1) -- views of an `inout` argument
          let vw ← (List.range g.nvw).mapM fun _ => do pick (if wild != never && !near.isEmpty && (← rnd 2) = 0 then near else ws) 0
          let rg ← (List.range g.nreg).mapM fun _ => pick lend (.loc 0)
          pure (.call f bs is vw rg x)
      match check R0 P nreg d S a with
      | some S' => out := (a, S', false); break
      | none => if planted || (wild != never && (← rnd wild) = 0) then out := (a, S, true); break
    let (b, S2, e) ← gen R0 P nreg (if out.2.2 then never else wild) isIn sz d out.2.1
    return (.seq out.1 b, S2, e || out.2.2)
def genProg (R0 : Rules) (wild : Nat) : R (List Fn) := do
  let mut hd : List Fn := [⟨0,0,0,0,.skip,.none⟩]
  for _ in [0,1] do
    let nby ← rnd 3; let nin ← rnd 3; let nvw ← rnd 2; let nreg ← rnd 2
    let r ← match ← rnd 4 with
      | 0 => pure Ret.none
      | 1 => pure (if nvw = 1 then .view 0 0 else .none)
      | _ => do
        let x ← rnd 7
        pure (.own (if nby ≤ x ∧ x < nby + nin then 7 else x) (← do
          let l := (if nin > 0 then [Sym.dest] else []) ++ (List.range nby).map Sym.arg ++ (if nreg > 0 then [.reg 0, .reg 0] else [])
          let a ← pick (if l = [.arg 0] then l else .heap :: l) .heap; let b ← pick l .heap
          pure (if a = b || a = .heap || (← rnd 2) = 0 then [a] else [a, b])))
    hd := hd ++ [⟨nby, nin, nvw, nreg, .skip, r⟩]
  let mut out := []
  let which ← rnd 3
  let bad := if wild = never then 9 else which -- the function with a planted mistake
  for f in hd do
    let main := out.isEmpty
    let mistake := out.length = bad
    let mut g := f
    for _ in [0:12] do
      let (b, _, e) ← gen R0 hd f.nreg (if mistake then wild else never) (fun x => decide (f.nby ≤ x ∧ x < f.nby + f.nin)) (if main then 9 else 3) 0 (startSt f)
      g := { f with body := b }
      if if mistake then e else checkFn R0 hd g then break
    out := out ++ [g]
  return out
/-! ### Printing as Gijk source -/

structure Names where
  fn : Fn
  id : String

def Names.var (n : Names) (x : Nat) : String := (if n.fn.nby ≤ x ∧ x < n.fn.nby + n.fn.nin then "q" else "v") ++ toString x
def symText : Sym → String
  | .loc k => s!"r{k}" | .reg i => s!"g{i}" | .arg i => s!"p{i}" | _ => "heap"
def using' : Sym → String
  | .heap => "" | r => " using " ++ symText r
def fresh (r : Sym) : String := "L.{ tag: format(\"tag {n}\")" ++ using' r ++ ", items: List<L>.new()" ++ using' r ++ " }"
def coinText : String := "(n / 65536) % 2 == 0"

/-- `d` region blocks are open, and the text starts `k` levels to the right. -/
def lines (m : Names) (P : List Fn) : Nat → Nat → Stmt → List String
  | d, k, c =>
    let at' (s : String) := String.ofList (List.replicate (4 * k) ' ') ++ s
    let v := m.var
    match c with
    | .skip => []
    | .seq a b => lines m P d k a ++ lines m P d k b
    | .ite a b => [at' "n = next(n)", at' s!"if {coinText}:", at' "    n = next(n)"] ++ lines m P d (k+1) a ++
        [at' "else:", at' "    n = next(n)"] ++ lines m P d (k+1) b
    | .loop a => [at' "n = next(n)", at' s!"while {coinText}:", at' "    n = next(n)"] ++ lines m P d (k+1) a
    | .new x r => [at' s!"{v x} = {fresh r}"]
    | .copy x y r => [at' s!"{v x} = {v y}.copy(){using' r}"]
    | .copyV x u r => [at' s!"{v x} = w{u}.copy(){using' r}"]
    | .move x y => [at' s!"{v x} = {v y}"]
    | .both x y z => [at' s!"{v x} = both({v y}, {v z})"]
    | .append x y => [at' s!"{v x}.items.append({v y})"]
    | .pop x y => [at' s!"{v x} = {v y}.items.pop() ?? {fresh .heap}"]
    | .use x => [at' s!"n = next(n + touch({v x}))"]
    | .drop x => [at' s!"eat({v x})"]
    | .view w x => [at' s!"w{w} = view {v x}"]
    | .useV w => [at' s!"n = next(n + touch(w{w}))"]
    | .region a => [at' s!"region r{d}:", at' "    n = next(n)"] ++ lines m P (d+1) (k+1) a
    | .reset j => [at' s!"r{j}.reset()"]
    | .resetP i => [at' s!"g{i}.reset()"]
    | .call f bys ins vws regs res =>
      let args := bys.map v ++ ins.map (fun x => "inout " ++ v x) ++ vws.map (fun w => s!"w{w}") ++
        regs.map (fun r => "inout " ++ symText r) ++ ["n", "depth + 1"]
      let call := s!"{m.id}_{f}({", ".intercalate args})"
      match (P.getD f ⟨0,0,0,0,.skip,.none⟩).ret with
      | .none => [at' call]
      | .own _ _ => [at' s!"{v res} = {call}"]
      | .view _ _ => [at' s!"w{res} = {call}"]

def fnText (id : String) (P : List Fn) (i : Nat) (f : Fn) : List String :=
  let m : Names := ⟨f, id⟩
  let params := (List.range f.nby).map (s!"p{·}: L") ++ (List.range f.nin).map (fun j => s!"q{f.nby + j}: inout L") ++
    (List.range f.nvw).map (s!"z{·}: view L") ++ (List.range f.nreg).map (s!"g{·}: inout Region") ++ ["seed: i64", "depth: i64"]
  -- With one possible source, `from` may be left out. Both ways are printed.
  let result := match f.ret with
    | .none => ""
    | .own _ [.heap] => " -> L"
    | .own _ [.arg 0] => if f.nby = 1 && f.nin = 0 && f.nreg = 0 && i = 1 then " -> L" else " -> L from p0"
    | .own _ srcs => " -> L from " ++ ", ".intercalate (srcs.map fun s => if s = Sym.dest then s!"q{f.nby}" else symText s)
    | .view _ j => s!" -> view L from z{j}"
  let stop := match f.ret with
    | .none => "return" | .own _ _ => "return " ++ fresh .heap | .view _ j => s!"return z{j}"
  let last := match f.ret with
    | .none => [] | .own x _ => ["    return " ++ m.var x] | .view w _ => [s!"    return w{w}"]
  let body := lines m P 0 1 f.body ++ last
  let used (name : String) : Bool := body.any fun l => (l.splitOn name).length > 1
  [s!"fn {id}_{i}({", ".intercalate params}){result}:", "    var n = seed", "    if depth > 3:", "        " ++ stop] ++
  ((List.range 8).filterMap (fun x => if x < f.nby then some s!"    var v{x} = p{x}"
    else if x < f.nby + f.nin || !used s!"v{x}" then none else some s!"    var v{x}: L")) ++
  ((List.range 8).filterMap fun w => if w < f.nvw then some s!"    var w{w} = z{w}"
    else if used s!"w{w}" then some s!"    var w{w}: view L" else none) ++ body

/-- Everything a program needs besides its own functions. -/
def header : String := "struct L:
    tag: String
    items: List<L>

fn next(n: i64) -> i64:
    return (n * 1103515 + 12345) % 2147483648

fn touch(x: view L) -> i64:
    var sum = i64(x.tag.len)
    for item in x.items:
        sum += touch(item)
    return sum % 1000

fn eat(x: L):
    return

fn both(a: L, b: L) -> L from a, b:
    eat(b)
    return a
"

def printMain (n seed : Nat) : IO Unit := do
  let out ← IO.getStdout
  let mut s : UInt64 := 88172645463325252 + 7919 * seed.toUInt64
  out.putStr header
  for i in [0:n] do
    let (p, s') := (genProg (if i % 2 = 0 then newRules else ⟨false,false,false,false⟩) (if i % 4 < 2 then never else 6)).run s; s := s'
    let text := ((p.zipIdx.map fun (f, j) => fnText s!"p{i}" p j f)).flatten
    out.putStrLn (s!"// #{i} {if checkProg newRules p then "accept" else "reject"}\n" ++ "\n".intercalate text)

def fuzzMain (args : List String) : IO Unit := do
  let n := (args.head?.bind (·.toNat?)).getD 1000
  let mut s : UInt64 := 88172645463325252 + 7919 * ((args.getD 1 "0").toNat?.getD 0).toUInt64
  let mut acc := 0; let mut accBad := 0; let mut rejBad := 0; let mut fin := 0
  let mut accV8 := 0; let mut v8Bad := 0; let mut runs := 0
  let old : Rules := ⟨false,false,false,false⟩
  for i in [0:n] do
    let (p, s') := (genProg (if i % 2 = 0 then newRules else old) (if i % 4 < 2 then never else 6)).run s; s := s'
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
def main (args : List String) : IO Unit :=
  match args with
  | "print" :: rest => Gijk.printMain ((rest.head?.bind (·.toNat?)).getD 1000) (((rest.getD 1 "0").toNat?).getD 0)
  | _ => Gijk.fuzzMain args
