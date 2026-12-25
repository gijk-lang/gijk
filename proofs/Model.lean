/-
  Gijk memory rules: core model.
  A program is run with an explicit memory in which regions really die.
  `Res.bad` is reached whenever a program reads memory whose region has ended or
  been reset, uses a moved or dropped value, uses a view whose container was
  changed or moved, or passes overlapping arguments to a call.
-/
namespace Gijk

/-! ### Static regions, as the checker sees them -/

inductive Sym
  | heap              -- lives as long as the program
  | dest              -- the region shared by all `inout` parameters
  | arg (i : Nat)     -- the region of by-value parameter i
  | reg (i : Nat)     -- the region passed as `Region` parameter i
  | loc (k : Nat)     -- the k-th nested `region` block of this function
  deriving DecidableEq, Repr

/-- `outlives a b`: the checker knows that region a lives at least as long as b. -/
def outlives : Sym → Sym → Bool
  | .heap, _ => true
  | .loc j, .loc k => decide (j ≤ k)
  | .loc _, _ => false
  | _, .loc _ => true
  | .arg _, .dest => true
  | a, b => decide (a = b)

/-! A value made from several others can have parts in several regions, such as a struct with a text from each of two
    parameters. The checker keeps the list of them, and the value is usable while all of them are there. -/

/-- The parts in `as` stay as long as something in `bs` does. With one region in each, this is `outlives`. -/
def outlivesAll (as bs : List Sym) : Bool := as.all fun a => bs.any fun b => outlives a b

/-- A fixed order, so that the same regions always give the same list. -/
def Sym.before : Sym → Sym → Bool
  | .heap, _ => true
  | _, .heap => false
  | .dest, _ => true
  | _, .dest => false
  | .arg i, .arg j => decide (i ≤ j)
  | .arg _, _ => true
  | _, .arg _ => false
  | .reg i, .reg j => decide (i ≤ j)
  | .reg _, _ => true
  | _, .reg _ => false
  | .loc i, .loc j => decide (i ≤ j)

def insertSym (s : Sym) : List Sym → List Sym
  | [] => [s]
  | t :: ts => if s.before t then s :: t :: ts else t :: insertSym s ts

/-- Adds a region. One that outlives another in the list says nothing new, so only the shortest-lived are kept. -/
def addSym (l : List Sym) (s : Sym) : List Sym :=
  if l.any fun h => outlives s h then l else insertSym s (l.filter fun h => !outlives h s)

def join (as bs : List Sym) : List Sym := bs.foldl addSym as

inductive Own
  | var (x : Nat)     -- the view borrows local variable x
  | par (j : Nat)     -- the view is view parameter j
  deriving DecidableEq, Repr

inductive Stmt
  | skip
  | seq (a b : Stmt)
  | ite (a b : Stmt)                  -- either branch may run
  | loop (a : Stmt)                   -- any number of rounds may run
  | new (x : Nat) (r : Sym)           -- var x = List.new() using r
  | copy (x y : Nat) (r : Sym)        -- var x = y.copy() using r
  | copyV (x v : Nat) (r : Sym)       -- var x = v.copy() using r, v a view
  | move (x y : Nat)                  -- var x = y
  | both (x y z : Nat)                -- var x = Pair.{ first: y, second: z }, both are moved
  | append (x y : Nat)                -- x.append(y), y is moved
  | pop (x y : Nat)                   -- var x = y.pop()
  | use (x : Nat)
  | drop (x : Nat)
  | view (v x : Nat)                  -- let v = view x
  | useV (v : Nat)
  | region (a : Stmt)
  | reset (k : Nat)                   -- reset a region this function opened
  | resetP (i : Nat)                  -- reset a region received as a parameter
  | call (f : Nat) (bys ins vws : List Nat) (regs : List Sym) (res : Nat)
  deriving Repr

inductive Ret
  | none
  | own (x : Nat) (srcs : List Sym)   -- returns variable x, `from` all of `srcs`
  | view (v j : Nat)                  -- returns view v, `from` view parameter j
  deriving Repr

/-- Variables 0..nby-1 are the by-value parameters, the next `nin` the `inout` ones. -/
structure Fn where
  nby : Nat
  nin : Nat
  nvw : Nat
  nreg : Nat
  body : Stmt
  ret : Ret
  deriving Repr

/-! ### Running a program -/

/-- An owned value: every buffer records the region position and epoch it lives in. -/
inductive Val
  | leaf
  | node (id p e : Nat) (items : Val)
  | cons (hd tl : Val)
  | pair (id : Nat) (a b : Val)       -- a struct made from two values; it has no buffer of its own
  deriving Repr

def Val.id : Val → Nat
  | .node i _ _ _ => i
  | .pair i _ _ => i
  | _ => 0

/-- `n` regions are open. Position p has epoch `ep p`; reset and reopening change it. -/
structure Glob where
  n : Nat
  ep : Nat → Nat
  fresh : Nat
  orc : List Bool                     -- decides every branch and loop

inductive RView
  | var (x id : Nat)
  | par (j : Nat)

structure Frame where
  env : Nat → Option Val
  vw : Nat → Option RView
  pv : Nat → Option Val
  regs : List Nat
  base : Nat

inductive Res
  | ok (F : Frame) (G : Glob)
  | bad
  | fuel

def live (G : Glob) : Val → Bool
  | .leaf => true
  | .node _ p e t => decide (p < G.n) && decide (G.ep p = e) && live G t
  | .cons h t => live G h && live G t
  | .pair _ a b => live G a && live G b

def upd {α : Type} (f : Nat → Option α) (x : Nat) (v : Option α) : Nat → Option α :=
  fun y => if y = x then v else f y

def read (F : Frame) (G : Glob) (x : Nat) : Option Val :=
  match F.env x with
  | some v => if live G v then some v else none
  | none => none

def readV (F : Frame) (G : Glob) (v : Nat) : Option Val :=
  match F.vw v with
  | some (.var x i) =>
    match read F G x with
    | some a => if a.id = i then some a else none
    | none => none
  | some (.par j) =>
    match F.pv j with
    | some a => if live G a then some a else none
    | none => none
  | none => none

def evalS (F : Frame) : Sym → Option Nat
  | .heap => some 0
  | .loc k => some (F.base + k)
  | .reg i => F.regs[i]?
  | _ => none

def retag (i p e : Nat) : Val → Val
  | .leaf => .leaf
  | .node _ _ _ t => .node i p e (retag i p e t)
  | .cons h t => .cons (retag i p e h) (retag i p e t)
  | .pair _ a b => .pair i (retag i p e a) (retag i p e b)

def appendVal (i : Nat) (y : Val) : Val → Val
  | .node _ p e t => .node i p e (.cons y t)
  | _ => .leaf

def popVal (i : Nat) : Val → Val × Val
  | .node _ p e (.cons h t) => (h, .node i p e t)
  | v => (.leaf, v)

def all? {α β : Type} (f : α → Option β) : List α → Option (List β)
  | [] => some []
  | a :: as => match f a, all? f as with
    | some b, some bs => some (b :: bs)
    | _, _ => none

def ownerIn (F : Frame) (xs : List Nat) (v : Nat) : Bool :=
  match F.vw v with
  | some (.var x _) => xs.contains x
  | _ => false

def distinct : List Nat → Bool
  | [] => true
  | a :: as => !as.contains a && distinct as

def tick (G : Glob) : Glob := { G with fresh := G.fresh + 1 }

def coin (G : Glob) : Bool × Glob :=
  match G.orc with
  | [] => (false, G)
  | b :: bs => (b, { G with orc := bs })

/-- After a call: moved arguments are gone, `inout` arguments hold the callee's final value. -/
def afterEnv (F F2 : Frame) (bys ins : List Nat) : Nat → Option Val :=
  fun x => if bys.contains x then none
    else match ins.findIdx? (· == x) with
      | some i => F2.env (bys.length + i)
      | none => F.env x

def exec (P : List Fn) : Nat → Stmt → Frame → Glob → Res
  | 0, _, _, _ => .fuel
  | k+1, c, F, G =>
    match c with
    | .skip => .ok F G
    | .seq a b => match exec P k a F G with
      | .ok F1 G1 => exec P k b F1 G1
      | r => r
    | .ite a b => match coin G with
      | (true, G1) => exec P k a F G1
      | (false, G1) => exec P k b F G1
    | .loop a => match coin G with
      | (true, G1) => match exec P k a F G1 with
        | .ok F2 G2 => exec P k (.loop a) F2 G2
        | r => r
      | (false, G1) => .ok F G1
    | .new x r => match evalS F r with
      | some p => if p < G.n then
          .ok { F with env := upd F.env x (some (.node G.fresh p (G.ep p) .leaf)) } (tick G)
        else .bad
      | none => .bad
    | .copy x y r => match read F G y, evalS F r with
      | some v, some p => if p < G.n then
          .ok { F with env := upd F.env x (some (retag G.fresh p (G.ep p) v)) } (tick G)
        else .bad
      | _, _ => .bad
    | .copyV x v r => match readV F G v, evalS F r with
      | some a, some p => if p < G.n then
          .ok { F with env := upd F.env x (some (retag G.fresh p (G.ep p) a)) } (tick G)
        else .bad
      | _, _ => .bad
    | .move x y => match read F G y with
      | some v => .ok { F with env := upd (upd F.env y none) x (some v) } G
      | none => .bad
    | .both x y z => match read F G y, read F G z with
      | some a, some b =>
        if y = z then .bad else
        .ok { F with env := upd (upd (upd F.env y none) z none) x (some (.pair G.fresh a b)) } (tick G)
      | _, _ => .bad
    | .append x y => match read F G x, read F G y with
      | some a, some b =>
        if x = y then .bad else
        .ok { F with env := upd (upd F.env y none) x (some (appendVal G.fresh b a)) } (tick G)
      | _, _ => .bad
    | .pop x y => match read F G y with
      | some a => if x = y then .bad else
        .ok { F with env := upd (upd F.env y (some (popVal G.fresh a).2)) x (some (popVal G.fresh a).1) } (tick G)
      | none => .bad
    | .use x => match read F G x with
      | some _ => .ok F G
      | none => .bad
    | .drop x => match read F G x with
      | some _ => .ok { F with env := upd F.env x none } G
      | none => .bad
    | .view v x => match read F G x with
      | some a => .ok { F with vw := upd F.vw v (some (.var x a.id)) } G
      | none => .bad
    | .useV v => match readV F G v with
      | some _ => .ok F G
      | none => .bad
    | .region a =>
      let G1 : Glob := { G with n := G.n + 1, fresh := G.fresh + 1,
                                ep := fun p => if p = G.n then G.fresh else G.ep p }
      match exec P k a F G1 with
      | .ok F2 G2 => .ok F2 { G2 with n := G2.n - 1 }
      | r => r
    | .reset j =>
      .ok F { G with fresh := G.fresh + 1,
                     ep := fun p => if p = F.base + j then G.fresh else G.ep p }
    | .resetP i => match F.regs[i]? with
      | some q => .ok F { G with fresh := G.fresh + 1,
                                 ep := fun p => if p = q then G.fresh else G.ep p }
      | none => .bad
    | .call f bys ins vws regs res =>
      match P[f]? with
      | none => .bad
      | some fn =>
        if (distinct (bys ++ ins) && !vws.any (ownerIn F (bys ++ ins))) = false then .bad else
        match all? (read F G) bys, all? (read F G) ins, all? (readV F G) vws, all? (evalS F) regs with
        | some bv, some iv, some vv, some rp =>
          let F1 : Frame := {
            env := fun x => (bv ++ iv)[x]?
            vw := fun v => if v < vv.length then some (.par v) else none
            pv := fun j => vv[j]?
            regs := rp
            base := G.n }
          match exec P k fn.body F1 G with
          | .ok F2 G2 =>
            if ((List.range ins.length).all fun i => (read F2 G2 (bys.length + i)).isSome) = false
            then .bad else
            let env' := afterEnv F F2 bys ins
            match fn.ret with
            | .none => .ok { F with env := env' } G2
            | .own x _ => match read F2 G2 x with
              | some v => if bys.length ≤ x ∧ x < bys.length + ins.length then .bad
                  else .ok { F with env := upd env' res (some v) } G2
              | none => .bad
            | .view v _ => match F2.vw v with
              | some (.par j) => match vws[j]? with
                | some w => .ok { F with env := env', vw := upd F.vw res (F.vw w) } G2
                | none => .bad
              | _ => .bad
          | r => r
        | _, _, _, _ => .bad

/-! ### The checker -/

/-- Each switch is one of the new rules. The old design is recovered by turning one off. -/
structure Rules where
  flow : Bool        -- by-value arguments must outlive the `inout` arguments
  oneDest : Bool     -- all `inout` arguments share one region
  ownerReset : Bool  -- only the function that opened a region may reset it
  deepReset : Bool   -- a reset also ends values in shorter-lived regions

def newRules : Rules := ⟨true, true, true, true⟩

structure St where
  s : List (Nat × List Sym)           -- usable variables and the regions of their parts
  w : List (Nat × Own)                -- usable views and what they borrow

def has (l : List (Nat × List Sym)) (x : Nat) : Bool := l.any fun e => decide (e.1 = x)

def ownedOk (l : List (Nat × List Sym)) : Own → Bool
  | .var x => has l x
  | .par _ => true

/-- Keep only the views whose owner is still usable. -/
def norm (s : List (Nat × List Sym)) (w : List (Nat × Own)) : St :=
  ⟨s, w.filter fun e => ownedOk s e.2⟩

def look {α : Type} (l : List (Nat × α)) (x : Nat) : Option α :=
  match l with
  | [] => none
  | e :: es => if e.1 = x then some e.2 else look es x

def killW (w : List (Nat × Own)) (x : Nat) : List (Nat × Own) :=
  w.filter fun e => decide (e.2 ≠ .var x)

def kill (S : St) (x : Nat) : St :=
  ⟨S.s.filter fun e => decide (e.1 ≠ x), killW S.w x⟩

def killAll (S : St) : List Nat → St
  | [] => S
  | x :: xs => killAll (kill S x) xs

def setVar (S : St) (x : Nat) (r : List Sym) : St :=
  let K := kill S x; ⟨(x, r) :: K.s, K.w⟩

def setAll (S : St) (r : List Sym) : List Nat → St
  | [] => S
  | x :: xs => setAll (setVar S x r) r xs

/-- Moved arguments are gone; `inout` arguments keep their region. -/
def afterSt (S : St) (dst : Option (List Sym)) (bys ins : List Nat) : St :=
  match dst with
  | some a => setAll (killAll S bys) a ins
  | none => killAll S bys

def setView (S : St) (v : Nat) (o : Own) : St :=
  ⟨S.s, (v, o) :: S.w.filter fun e => decide (e.1 ≠ v)⟩

/-- Regions a statement may allocate in. -/
def usable (nreg d : Nat) : Sym → Bool
  | .heap => true
  | .loc k => decide (k < d)
  | .reg i => decide (i < nreg)
  | _ => false

def sub (A B : St) : Bool :=
  (A.s.all fun e => B.s.contains e) && (A.w.all fun e => B.w.contains e)

def meet (A B : St) : St :=
  norm (A.s.filter fun e => B.s.contains e) (A.w.filter fun e => B.w.contains e)

/-- What a region in a signature means for the caller. -/
def mapRet (d : Option (List Sym)) (bs : List (List Sym)) (regs : List Sym) : Sym → Option (List Sym)
  | .heap => some [.heap]
  | .dest => d
  | .arg i => bs[i]?
  | .reg i => (regs[i]?).map fun r => [r]
  | .loc _ => none

/-- `from a, b`: the caller only knows that the parts of the result are in the regions of `a` and `b`. -/
def mapRets (d : Option (List Sym)) (bs : List (List Sym)) (regs : List Sym) : List Sym → Option (List Sym)
  | [] => none
  | [s] => mapRet d bs regs s
  | s :: ss => match mapRet d bs regs s, mapRets d bs regs ss with
    | some a, some b => some (join a b)
    | _, _ => none

def sameDest (R : Rules) : List (List Sym) → Option (Option (List Sym))
  | [] => some none
  | a :: as => if !R.oneDest || as.all (fun b => decide (b = a)) then some (some a) else none

def flowOk (R : Rules) (bs : List (List Sym)) : Option (List Sym) → Bool
  | none => true
  | some a => !R.flow || bs.all fun b => outlivesAll b a

def ownerFree (xs : List Nat) : Own → Bool
  | .var x => !xs.contains x
  | .par _ => true

/-- What is usable before every round of a loop. `f` checks one round. When a round does not leave everything as it
    was, the loop is checked again with only the part that stayed. Each new try has less, so `n` tries are enough. -/
def loopSt (f : St → Option St) : Nat → St → Option St
  | 0, _ => none
  | n+1, S => match f S with
    | some A => if sub S A then some S else loopSt f n (meet S A)
    | none => none

def check (R : Rules) (P : List Fn) (nreg : Nat) : Nat → St → Stmt → Option St
  | _, S, .skip => some S
  | d, S, .seq a b => match check R P nreg d S a with
    | some S1 => check R P nreg d S1 b
    | none => none
  | d, S, .ite a b => match check R P nreg d S a, check R P nreg d S b with
    | some A, some B => some (meet A B)
    | _, _ => none
  | d, S, .loop a => loopSt (fun T => check R P nreg d T a) (S.s.length + S.w.length + 1) S
  | d, S, .new x r => if usable nreg d r then some (setVar S x [r]) else none
  | d, S, .copy x y r => match look S.s y with
    | some _ => if usable nreg d r then some (setVar S x [r]) else none
    | none => none
  | d, S, .copyV x v r => match look S.w v with
    | some _ => if usable nreg d r then some (setVar S x [r]) else none
    | none => none
  | _, S, .move x y => match look S.s y with
    | some a => some (setVar (kill S y) x a)
    | none => none
  | _, S, .both x y z => match look S.s y, look S.s z with
    | some a, some b => if y ≠ z then some (setVar (kill (kill S y) z) x (join a b)) else none
    | _, _ => none
  | _, S, .append x y => match look S.s x, look S.s y with
    | some a, some b =>
      if x ≠ y ∧ outlivesAll b a = true then
        some (setVar (kill S y) x a)
      else none
    | _, _ => none
  | _, S, .pop x y => match look S.s y with
    | some a => if x ≠ y then some (setVar (setVar S y a) x a) else none
    | none => none
  | _, S, .use x => match look S.s x with
    | some _ => some S
    | none => none
  | _, S, .drop x => match look S.s x with
    | some _ => some (kill S x)
    | none => none
  | _, S, .view v x => match look S.s x with
    | some _ => some (setView S v (.var x))
    | none => none
  | _, S, .useV v => match look S.w v with
    | some _ => some S
    | none => none
  | d, S, .region a => match check R P nreg (d+1) S a with
    | some A => some (norm (A.s.filter fun e => e.2.all fun s => outlives s (.loc d) && decide (s ≠ .loc d)) A.w)
    | none => none
  | d, S, .reset k =>
    if k < d then
      if R.deepReset then
        some (norm (S.s.filter fun e => e.2.all fun s => outlives s (.loc k) && decide (s ≠ .loc k)) S.w)
      else some (norm (S.s.filter fun e => !e.2.contains (.loc k)) S.w)
    else none
  | _, S, .resetP i =>
    if R.ownerReset then none
    else some (norm (S.s.filter fun e => !e.2.contains (.reg i)) S.w)
  | d, S, .call f bys ins vws regs res =>
    match P[f]? with
    | none => none
    | some fn =>
      match all? (look S.s) bys, all? (look S.s) ins, all? (look S.w) vws with
      | some bs, some is, some os =>
        match sameDest R is with
        | none => none
        | some dst =>
          if (decide (bys.length = fn.nby) && decide (ins.length = fn.nin)
              && decide (vws.length = fn.nvw) && decide (regs.length = fn.nreg)
              && distinct (bys ++ ins) && os.all (ownerFree (bys ++ ins))
              && flowOk R bs dst && regs.all (usable nreg d)) = true then
            let K := afterSt S dst bys ins
            match fn.ret with
            | .none => some K
            | .own _ srcs => match mapRets dst bs regs srcs with
              | some r => some (setVar K res r)
              | none => none
            | .view _ j => match vws[j]? with
              | some w => match look S.w w with
                | some o => some (setView K res o)
                | none => none
              | none => none
          else none
      | _, _, _ => none

def startSt (fn : Fn) : St :=
  ⟨(List.range fn.nby).map (fun i => (i, [Sym.arg i])) ++
   (List.range fn.nin).map (fun i => (fn.nby + i, [Sym.dest])),
   (List.range fn.nvw).map fun j => (j, Own.par j)⟩

def retOk (fn : Fn) (S : St) : Ret → Bool
  | .none => true
  | .own x srcs => match look S.s x with
    | some a => outlivesAll a srcs && decide (x < fn.nby ∨ fn.nby + fn.nin ≤ x) &&
        srcs.all fun s => match s with | .loc _ => false | _ => true
    | none => false
  | .view v j => match look S.w v with
    | some o => decide (o = .par j)
    | none => false

/-- A function is checked once, from its signature, without looking at any caller. -/
def checkFn (R : Rules) (P : List Fn) (fn : Fn) : Bool :=
  match check R P fn.nreg 0 (startSt fn) fn.body with
  | some S => ((List.range fn.nin).all fun i => match look S.s (fn.nby + i) with
      | some a => outlivesAll a [.dest]
      | none => false) && retOk fn S fn.ret
  | none => false

def isMain (fn : Fn) : Bool :=
  decide (fn.nby = 0) && decide (fn.nin = 0) && decide (fn.nvw = 0) && decide (fn.nreg = 0)

/-- Function 0 is `main`. -/
def checkProg (R : Rules) (P : List Fn) : Bool :=
  (P.all (checkFn R P)) && (match P[0]? with | some m => isMain m | none => false)

def startG (orc : List Bool) : Glob := ⟨1, fun _ => 0, 1, orc⟩
def startF : Frame := ⟨fun _ => none, fun _ => none, fun _ => none, [], 1⟩

def run (P : List Fn) (fuel : Nat) (orc : List Bool) : Res :=
  match P[0]? with
  | some m => exec P fuel m.body startF (startG orc)
  | none => .bad

def isBad : Res → Bool
  | .bad => true
  | _ => false

end Gijk
