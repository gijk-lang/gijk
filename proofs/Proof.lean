import Model
namespace Gijk

/-- Every buffer in the value lives in an open region at position ≤ b, in its current epoch. -/
def Good (G : Glob) (b : Nat) : Val → Prop
  | .leaf => True
  | .node _ p e t => p ≤ b ∧ p < G.n ∧ G.ep p = e ∧ Good G b t
  | .cons h t => Good G b h ∧ Good G b t
  | .pair _ a c => Good G b a ∧ Good G b c

theorem Good.live {G b v} (h : Good G b v) : live G v = true := by
  induction v with
  | leaf => rfl
  | node i p e t ih => simp [Good] at h; simp [Gijk.live, h, ih h.2.2.2]
  | cons a t iha iht => simp [Good] at h; simp [Gijk.live, iha h.1, iht h.2]
  | pair _ a t iha iht => simp [Good] at h; simp [Gijk.live, iha h.1, iht h.2]

theorem good_of_live {G v} (h : live G v = true) : Good G (G.n - 1) v := by
  induction v with
  | leaf => trivial
  | node i p e t ih =>
    simp [Gijk.live] at h
    exact ⟨by omega, h.1.1, h.1.2, ih h.2⟩
  | cons a t iha iht => simp [Gijk.live] at h; exact ⟨iha h.1, iht h.2⟩
  | pair _ a t iha iht => simp [Gijk.live] at h; exact ⟨iha h.1, iht h.2⟩

theorem Good.move {G G' b b' v} (h : Good G b v) (hb : b ≤ b')
    (hg : ∀ p, p ≤ b → p < G.n → p < G'.n ∧ G'.ep p = G.ep p) : Good G' b' v := by
  induction v with
  | leaf => trivial
  | node i p e t ih =>
    obtain ⟨h1, h2, h3, h4⟩ := h
    have := hg p h1 h2
    exact ⟨by omega, this.1, by rw [this.2]; exact h3, ih h4⟩
  | cons a t iha iht => exact ⟨iha h.1, iht h.2⟩
  | pair _ a t iha iht => exact ⟨iha h.1, iht h.2⟩

theorem Good.mono {G b b' v} (h : Good G b v) (hb : b ≤ b') : Good G b' v :=
  h.move hb fun _ _ h => ⟨h, rfl⟩

theorem good_retag {G b p} (i : Nat) (v : Val) (h1 : p ≤ b) (h2 : p < G.n) :
    Good G b (retag i p (G.ep p) v) := by
  induction v with
  | leaf => trivial
  | node _ _ _ t ih => exact ⟨h1, h2, rfl, ih⟩
  | cons a t iha iht => exact ⟨iha, iht⟩
  | pair _ a t iha iht => exact ⟨iha, iht⟩

theorem good_append {G b a y} (i : Nat) (ha : Good G b a) (hy : Good G b y) :
    Good G b (appendVal i y a) := by
  cases a with
  | node j p e t => obtain ⟨h1, h2, h3, h4⟩ := ha; exact ⟨h1, h2, h3, hy, h4⟩
  | _ => trivial

theorem good_pop {G b a} (i : Nat) (ha : Good G b a) :
    Good G b (popVal i a).1 ∧ Good G b (popVal i a).2 := by
  unfold popVal
  split
  · obtain ⟨h1, h2, h3, h4, h5⟩ := ha; exact ⟨h4, h1, h2, h3, h5⟩
  · exact ⟨trivial, ha⟩

/-! ### Meaning of the static regions -/

def inScope (d : Nat) : Sym → Prop
  | .loc k => k < d
  | _ => True

/-- `ρ` gives the run-time position of every static region of the current function. -/
structure WF (ρ : Sym → Nat) (F : Frame) (d : Nat) (G : Glob) : Prop where
  pos : 0 < F.base
  n : G.n = F.base + d
  heap : ρ .heap = 0
  loc : ∀ k, ρ (.loc k) = F.base + k
  reg : ∀ i p, F.regs[i]? = some p → ρ (.reg i) = p
  outer : ∀ s, (∀ k, s ≠ .loc k) → ρ s < F.base
  arg : ∀ i, ρ (.arg i) ≤ ρ .dest

theorem WF.lt {ρ F d G} (w : WF ρ F d G) {s} (h : inScope d s) : ρ s < G.n := by
  have := w.n
  cases s with
  | loc k => rw [w.loc]; simp [inScope] at h; omega
  | heap => have := w.outer .heap (by simp); omega
  | dest => have := w.outer .dest (by simp); omega
  | arg i => have := w.outer (.arg i) (by simp); omega
  | reg i => have := w.outer (.reg i) (by simp); omega

/-- The checker's `outlives` is truthful. -/
theorem outlives_sound {ρ F d G a b} (w : WF ρ F d G) (h : outlives a b = true) : ρ a ≤ ρ b := by
  have hl := w.loc
  have ho := w.outer
  have ha := w.arg
  have hh := w.heap
  cases a <;> cases b <;> simp [outlives] at h <;> try (first | omega | (subst h; omega))
  all_goals first
    | (rename_i i j; rw [hl]; have := ho (.arg i) (by simp); omega)
    | (rename_i i j; rw [hl]; have := ho (.reg i) (by simp); omega)
    | (rename_i j; rw [hl]; have := ho .dest (by simp); omega)
    | (rw [hl, hl]; omega)
    | exact ha _
    | simp_all

/-! A value whose parts are in several regions lasts as long as the shortest-lived of them. -/

/-- The position of the shortest-lived region in the list. -/
def top (ρ : Sym → Nat) : List Sym → Nat
  | [] => 0
  | r :: rs => max (ρ r) (top ρ rs)

theorem le_top {ρ rs r} (h : r ∈ rs) : ρ r ≤ top ρ rs := by
  induction rs with
  | nil => simp at h
  | cons a as ih =>
    simp only [top]
    rcases List.mem_cons.1 h with h | h
    · subst h; omega
    · have := ih h; omega

theorem top_le {ρ rs b} (h : ∀ r ∈ rs, ρ r ≤ b) : top ρ rs ≤ b := by
  induction rs with
  | nil => simp [top]
  | cons a as ih =>
    have h1 := h a (by simp)
    have h2 := ih fun r hr => h r (by simp [hr])
    simp only [top]; omega

theorem top_one {ρ r} : top ρ [r] = ρ r := by simp [top]

theorem outlivesAll_sound {ρ F d G as bs} (w : WF ρ F d G) (h : outlivesAll as bs = true) : top ρ as ≤ top ρ bs := by
  apply top_le
  intro a ha
  obtain ⟨b, hb, ho⟩ := List.any_eq_true.1 (List.all_eq_true.1 h a ha)
  exact Nat.le_trans (outlives_sound w ho) (le_top hb)

theorem mem_insertSym {s t l} : t ∈ insertSym s l ↔ t = s ∨ t ∈ l := by
  induction l with
  | nil => simp [insertSym]
  | cons a as ih =>
    simp only [insertSym]
    split
    · simp
    · simp only [List.mem_cons, ih]
      constructor
      · rintro (h | h | h) <;> simp [h]
      · rintro (h | h | h) <;> simp [h]

/-- Leaving out regions that outlive another one does not make the value last longer. -/
theorem addSym_top {ρ F d G l s} (w : WF ρ F d G) : top ρ l ≤ top ρ (addSym l s) ∧ ρ s ≤ top ρ (addSym l s) := by
  unfold addSym
  split
  · rename_i h
    obtain ⟨t, ht, ho⟩ := List.any_eq_true.1 h
    exact ⟨Nat.le_refl _, Nat.le_trans (outlives_sound w ho) (le_top ht)⟩
  · have hs : ρ s ≤ top ρ (insertSym s (l.filter fun h => !outlives h s)) := le_top (mem_insertSym.2 (.inl rfl))
    refine ⟨top_le fun r hr => ?_, hs⟩
    by_cases ho : outlives r s = true
    · exact Nat.le_trans (outlives_sound w ho) hs
    · exact le_top (mem_insertSym.2 (.inr (List.mem_filter.2 ⟨hr, by simp [ho]⟩)))

theorem mem_addSym {l s t} (h : t ∈ addSym l s) : t ∈ l ∨ t = s := by
  unfold addSym at h
  split at h
  · exact .inl h
  · rcases mem_insertSym.1 h with h | h
    · exact .inr h
    · exact .inl (List.mem_filter.1 h).1

theorem join_top {ρ F d G as bs} (w : WF ρ F d G) : top ρ as ≤ top ρ (join as bs) ∧ top ρ bs ≤ top ρ (join as bs) := by
  induction bs generalizing as with
  | nil => exact ⟨Nat.le_refl _, by simp [top]⟩
  | cons b bs ih =>
    have h1 := addSym_top (l := as) (s := b) w
    have h2 := ih (as := addSym as b)
    show top ρ as ≤ top ρ (join (addSym as b) bs) ∧ max (ρ b) (top ρ bs) ≤ top ρ (join (addSym as b) bs)
    omega

theorem mem_join {as bs t} (h : t ∈ join as bs) : t ∈ as ∨ t ∈ bs := by
  induction bs generalizing as with
  | nil => exact .inl h
  | cons b bs ih =>
    rcases ih (as := addSym as b) h with h | h
    · rcases mem_addSym h with h | h
      · exact .inl h
      · exact .inr (by simp [h])
    · exact .inr (by simp [h])

def inScopeAll (d : Nat) (rs : List Sym) : Prop := ∀ r ∈ rs, inScope d r

theorem inScope_one {d r} (h : inScope d r) : inScopeAll d [r] := by
  intro s hs; simp at hs; subst hs; exact h

theorem inScope_join {d as bs} (ha : inScopeAll d as) (hb : inScopeAll d bs) : inScopeAll d (join as bs) :=
  fun r hr => (mem_join hr).elim (ha r) (hb r)

theorem WF.top_lt {ρ F d G} (w : WF ρ F d G) {rs} (h : inScopeAll d rs) : top ρ rs < G.n := by
  have h0 : 0 < G.n := by have := w.n; have := w.pos; omega
  have : top ρ rs ≤ G.n - 1 := top_le fun r hr => by have := w.lt (h r hr); omega
  omega

theorem usable_sound {ρ F d G r} (w : WF ρ F d G) (h : usable F.regs.length d r = true) :
    evalS F r = some (ρ r) ∧ ρ r < G.n ∧ inScope d r := by
  cases r with
  | heap => exact ⟨by simp [evalS, w.heap], w.lt trivial, trivial⟩
  | loc k =>
    simp [usable] at h
    exact ⟨by simp [evalS, w.loc], w.lt h, h⟩
  | reg i =>
    simp [usable] at h
    have hi : F.regs[i]? = some F.regs[i] := List.getElem?_eq_getElem h
    exact ⟨by simp only [evalS]; rw [hi, w.reg i _ hi], w.lt trivial, trivial⟩
  | _ => simp [usable] at h

/-! ### The invariant -/

def ViewOk (S : List (Nat × List Sym)) (F : Frame) (G : Glob) (rv : Option RView) : Own → Prop
  | .var x => has S x = true ∧ ∃ a, F.env x = some a ∧ rv = some (.var x a.id)
  | .par j => rv = some (.par j) ∧ ∃ a, F.pv j = some a ∧ Good G (F.base - 1) a

structure Inv (S : St) (d : Nat) (ρ : Sym → Nat) (F : Frame) (G : Glob) : Prop where
  s : ∀ x r, (x, r) ∈ S.s → inScopeAll d r ∧ ∃ a, F.env x = some a ∧ Good G (top ρ r) a
  w : ∀ v o, (v, o) ∈ S.w → ViewOk S.s F G (F.vw v) o

theorem has_iff {l x} : has l x = true ↔ ∃ r, (x, r) ∈ l := by
  simp [has]

theorem look_mem {α} {l : List (Nat × α)} {x a} (h : look l x = some a) : (x, a) ∈ l := by
  induction l with
  | nil => simp [look] at h
  | cons e es ih =>
    obtain ⟨y, b⟩ := e
    simp only [look] at h
    split at h
    · simp_all
    · exact List.mem_cons_of_mem _ (ih h)

theorem Inv.kill {S d ρ F G} (i : Inv S d ρ F G) (x : Nat) (o : Option Val) :
    Inv (kill S x) d ρ { F with env := upd F.env x o } G := by
  constructor
  · intro y r h
    simp [Gijk.kill] at h
    have := i.s y r h.1
    simpa [upd, h.2] using this
  · intro v o' h
    simp [Gijk.kill, killW] at h
    have := i.w v o' h.1
    cases o' with
    | par j => exact this
    | var y =>
      have hy : y ≠ x := by intro e; exact h.2 (by rw [e])
      obtain ⟨h1, h2⟩ := this
      obtain ⟨r, hr⟩ := has_iff.1 h1
      refine ⟨has_iff.2 ⟨r, by simp [Gijk.kill, hr, hy]⟩, ?_⟩
      simpa [upd, hy] using h2

theorem Inv.set {S d ρ F G} (i : Inv S d ρ F G) (x : Nat) {r a} (hr : inScopeAll d r)
    (ha : Good G (top ρ r) a) :
    Inv (setVar S x r) d ρ { F with env := upd F.env x (some a) } G := by
  have k := i.kill x (some a)
  constructor
  · intro y r' h
    simp only [setVar, List.mem_cons] at h
    rcases h with h | h
    · cases h; exact ⟨hr, a, by simp [upd], ha⟩
    · exact k.s y r' h
  · intro v o h
    have := k.w v o h
    cases o with
    | par j => exact this
    | var y =>
      obtain ⟨h1, h2⟩ := this
      obtain ⟨r', hr'⟩ := has_iff.1 h1
      exact ⟨has_iff.2 ⟨r', List.mem_cons_of_mem _ hr'⟩, h2⟩

theorem Inv.setView {S d ρ F G} (i : Inv S d ρ F G) (v : Nat) {o rv}
    (h : ViewOk S.s F G rv o) : Inv (setView S v o) d ρ { F with vw := upd F.vw v rv } G := by
  constructor
  · exact i.s
  · intro u o' hu
    simp only [Gijk.setView, List.mem_cons, List.mem_filter, decide_eq_true_eq] at hu
    rcases hu with hu | ⟨hu, hne⟩
    · cases hu; simp only [upd, if_true]; cases o <;> exact h
    · have := i.w u o' hu
      simp only [upd, if_neg hne]; cases o' <;> exact this

/-- Passing to a smaller state, possibly after regions ended. -/
theorem Inv.shrink {S d ρ F G} (i : Inv S d ρ F G) {s w d' G'}
    (hs : ∀ x r, (x, r) ∈ s → (x, r) ∈ S.s ∧ inScopeAll d' r ∧
      ∀ p, p ≤ top ρ r → p < G.n → p < G'.n ∧ G'.ep p = G.ep p)
    (hw : ∀ e, e ∈ w → e ∈ S.w)
    (hb : ∀ p, p ≤ F.base - 1 → p < G.n → p < G'.n ∧ G'.ep p = G.ep p) :
    Inv (norm s w) d' ρ F G' := by
  constructor
  · intro x r h
    obtain ⟨h1, h2, h3⟩ := hs x r h
    obtain ⟨_, a, ha, hg⟩ := i.s x r h1
    exact ⟨h2, a, ha, hg.move (Nat.le_refl _) h3⟩
  · intro v o h
    simp only [norm, List.mem_filter] at h
    have := i.w v o (hw _ h.1)
    cases o with
    | par j => obtain ⟨h1, a, h2, h3⟩ := this; exact ⟨h1, a, h2, h3.move (Nat.le_refl _) hb⟩
    | var x => exact ⟨h.2, this.2⟩

theorem Inv.glob {S d ρ F G} (i : Inv S d ρ F G) {G' d'} (hd : d ≤ d') (hn : G.n ≤ G'.n)
    (he : ∀ p, p < G.n → G'.ep p = G.ep p) : Inv S d' ρ F G' := by
  constructor
  · intro x r h
    obtain ⟨h1, a, h2, h3⟩ := i.s x r h
    refine ⟨?_, a, h2, h3.move (Nat.le_refl _) fun p _ hp => ⟨by omega, he p hp⟩⟩
    intro q hq; have := h1 q hq
    cases q <;> simp_all [inScope]; omega
  · intro v o h
    have := i.w v o h
    cases o with
    | par j =>
      obtain ⟨h1, a, h2, h3⟩ := this
      exact ⟨h1, a, h2, h3.move (Nat.le_refl _) fun p _ hp => ⟨by omega, he p hp⟩⟩
    | var x => exact this

theorem Inv.read {S d ρ F G} (i : Inv S d ρ F G) {x r} (h : look S.s x = some r) :
    ∃ a, read F G x = some a ∧ F.env x = some a ∧ Good G (top ρ r) a ∧ inScopeAll d r := by
  obtain ⟨h1, a, h2, h3⟩ := i.s x r (look_mem h)
  exact ⟨a, by simp [Gijk.read, h2, h3.live], h2, h3, h1⟩

theorem Inv.readV {S d ρ F G} (i : Inv S d ρ F G) {v o} (h : look S.w v = some o) :
    ∃ a, readV F G v = some a ∧ live G a = true := by
  have := i.w v o (look_mem h)
  cases o with
  | par j =>
    obtain ⟨h1, a, h2, h3⟩ := this
    exact ⟨a, by simp [Gijk.readV, h1, h2, h3.live], h3.live⟩
  | var x =>
    obtain ⟨h0, a, h1, h2⟩ := this
    obtain ⟨r, hr⟩ := has_iff.1 h0
    obtain ⟨_, b, h3, h4⟩ := i.s x r hr
    rw [h1] at h3; cases h3
    exact ⟨a, by simp [Gijk.readV, h2, Gijk.read, h1, h4.live], h4.live⟩

/-! ### Calls -/

theorem all?_get {α β : Type} {f : α → Option β} {as : List α} {bs : List β} (h : all? f as = some bs) :
    bs.length = as.length ∧ ∀ (i : Nat) (a : α), as[i]? = some a → ∃ b, bs[i]? = some b ∧ f a = some b := by
  induction as generalizing bs with
  | nil => simp [all?] at h; subst h; simp
  | cons a as ih =>
    simp only [all?] at h
    split at h <;> try contradiction
    rename_i b bs' h1 h2
    cases h
    obtain ⟨l, g⟩ := ih h2
    refine ⟨by simp [l], fun i c hc => ?_⟩
    cases i with
    | zero => simp at hc; subst hc; exact ⟨b, by simp, h1⟩
    | succ i => simp at hc; simpa using g i c hc

theorem all?_ex {α β : Type} {f : α → Option β} {as : List α} (h : ∀ a ∈ as, ∃ b, f a = some b) :
    ∃ bs, all? f as = some bs := by
  induction as with
  | nil => exact ⟨[], rfl⟩
  | cons a as ih =>
    obtain ⟨b, hb⟩ := h a (by simp)
    obtain ⟨bs, hbs⟩ := ih fun c hc => h c (by simp [hc])
    exact ⟨b :: bs, by simp [all?, hb, hbs]⟩

theorem all?_mem {α β : Type} {f : α → Option β} {as : List α} {bs : List β} (h : all? f as = some bs) {a} (ha : a ∈ as) :
    ∃ b, b ∈ bs ∧ f a = some b := by
  obtain ⟨i, hi⟩ := List.mem_iff_getElem?.1 ha
  obtain ⟨b, hb, hf⟩ := (all?_get h).2 i a hi
  exact ⟨b, List.mem_iff_getElem?.2 ⟨i, hb⟩, hf⟩

theorem all?_mem' {α β : Type} {f : α → Option β} {as : List α} {bs : List β} (h : all? f as = some bs) {b} (hb : b ∈ bs) :
    ∃ a, a ∈ as ∧ f a = some b := by
  obtain ⟨i, hi⟩ := List.mem_iff_getElem?.1 hb
  obtain ⟨l, g⟩ := all?_get h
  have : i < as.length := by
    rw [← l]; exact (List.getElem?_eq_some_iff.1 hi).1
  obtain ⟨b', h1, h2⟩ := g i as[i] (List.getElem?_eq_getElem this)
  rw [hi] at h1; cases h1
  exact ⟨as[i], List.getElem_mem this, h2⟩

theorem frame_env (F : Frame) (e : Nat → Option Val) (h : ∀ y, e y = F.env y) :
    { F with env := e } = F := by
  have : e = F.env := funext h
  subst this; rfl

theorem Inv.killAll {S d ρ F G} (i : Inv S d ρ F G) (xs : List Nat) (e : Nat → Option Val)
    (h : ∀ y, y ∉ xs → e y = F.env y) : Inv (killAll S xs) d ρ { F with env := e } G := by
  induction xs generalizing S F with
  | nil => rw [frame_env F e fun y => h y (by simp)]; exact i
  | cons x xs ih =>
    have := ih (i.kill x (e x)) (by
      intro y hy
      by_cases hx : y = x
      · simp [upd, hx]
      · simp [upd, hx]; exact h y (by simp [hx, hy]))
    exact this

theorem Inv.setAll {S d ρ F G r} (i : Inv S d ρ F G) (hr : inScopeAll d r) (xs : List Nat)
    (e : Nat → Option Val) (h : ∀ y, y ∉ xs → e y = F.env y)
    (hx : ∀ x ∈ xs, ∃ a, e x = some a ∧ Good G (top ρ r) a) :
    Inv (setAll S r xs) d ρ { F with env := e } G := by
  induction xs generalizing S F with
  | nil => rw [frame_env F e fun y => h y (by simp)]; exact i
  | cons x xs ih =>
    obtain ⟨a, ha, hg⟩ := hx x (by simp)
    have := ih (i.set x hr hg) (by
      intro y hy
      by_cases hx : y = x
      · simp [upd, hx, ha]
      · simp [upd, hx]; exact h y (by simp [hx, hy])) (fun z hz => hx z (by simp [hz]))
    exact this

theorem mem_kill {S : St} {x v o} (h : (v, o) ∈ S.w) (ho : o ≠ .var x) :
    (v, o) ∈ (kill S x).w := by
  simp [kill, killW, h, ho]

theorem mem_killAll {S : St} {xs v o} (h : (v, o) ∈ S.w) (ho : ∀ x ∈ xs, o ≠ .var x) :
    (v, o) ∈ (killAll S xs).w := by
  induction xs generalizing S with
  | nil => exact h
  | cons x xs ih => exact ih (mem_kill h (ho x (by simp))) fun y hy => ho y (by simp [hy])

theorem mem_setAll {S : St} {r xs v o} (h : (v, o) ∈ S.w) (ho : ∀ x ∈ xs, o ≠ .var x) :
    (v, o) ∈ (setAll S r xs).w := by
  induction xs generalizing S with
  | nil => exact h
  | cons x xs ih => exact ih (mem_kill h (ho x (by simp))) fun y hy => ho y (by simp [hy])

theorem ownerFree_ne {xs o} (h : ownerFree xs o = true) : ∀ x ∈ xs, o ≠ .var x := by
  intro x hx e; subst e; simp [ownerFree] at h; exact h hx

/-! ### The main theorem -/

def Post (S : St) (d : Nat) (ρ : Sym → Nat) (F : Frame) (G : Glob) : Res → Prop
  | .bad => False
  | .fuel => True
  | .ok F' G' => Inv S d ρ F' G' ∧ G'.n = G.n ∧ (∀ p, p < F.base → G'.ep p = G.ep p) ∧
      F'.base = F.base ∧ F'.regs = F.regs

theorem WF.keep {ρ F d G F' G'} (w : WF ρ F d G) (hn : G'.n = G.n) (hb : F'.base = F.base)
    (hr : F'.regs = F.regs) : WF ρ F' d G' :=
  ⟨by rw [hb]; exact w.pos, by rw [hn, hb]; exact w.n, w.heap, by rw [hb]; exact w.loc,
   by rw [hr]; exact w.reg, by rw [hb]; exact w.outer, w.arg⟩

/-- Position of an optional region, with a default. -/
def posOf {α : Type} (f : α → Nat) (z : Nat) : Option α → Nat
  | some a => f a
  | none => z

theorem sameDest_all {R : Rules} (hR : R.oneDest = true) {is dst} (h : sameDest R is = some dst) :
    (is = [] ∧ dst = none) ∨ ∃ a, dst = some a ∧ is ≠ [] ∧ ∀ b ∈ is, b = a := by
  cases is with
  | nil => simp [sameDest] at h; exact .inl ⟨rfl, h.symm⟩
  | cons a as =>
    simp [sameDest, hR] at h
    refine .inr ⟨a, h.2.symm, by simp, ?_⟩
    intro b hb
    simp at hb
    rcases hb with rfl | hb
    · rfl
    · exact h.1 b hb

theorem read_some {F G x a} (h : read F G x = some a) : F.env x = some a ∧ live G a = true := by
  unfold read at h
  split at h
  · rename_i v hv
    split at h
    · cases h; exact ⟨hv, by assumption⟩
    · contradiction
  · contradiction

theorem findIdx?_some {xs : List Nat} {x i : Nat} (h : xs.findIdx? (· == x) = some i) :
    xs[i]? = some x := by
  obtain ⟨hi, h1, _⟩ := List.findIdx?_eq_some_iff_getElem.1 h
  rw [List.getElem?_eq_getElem hi]; simpa using h1

theorem findIdx?_ex {xs : List Nat} {x : Nat} (h : x ∈ xs) : ∃ i, xs.findIdx? (· == x) = some i := by
  cases hf : xs.findIdx? (· == x) with
  | some i => exact ⟨i, rfl⟩
  | none => rw [List.findIdx?_eq_none_iff] at hf; have := hf x h; simp at this

theorem findIdx?_no {xs : List Nat} {x : Nat} (h : x ∉ xs) : xs.findIdx? (· == x) = none := by
  rw [List.findIdx?_eq_none_iff]; intro y hy; simp; intro e; subst e; exact h hy

theorem distinct_append {xs ys : List Nat} (h : distinct (xs ++ ys) = true) :
    ∀ x ∈ ys, x ∉ xs := by
  induction xs with
  | nil => simp
  | cons a as ih =>
    simp [distinct] at h
    intro x hx
    have := ih h.2 x hx
    simp [this]
    intro e; subst e; exact h.1.2 hx

theorem not_contains {xs : List Nat} {x} (h : x ∉ xs) : xs.contains x = false := by
  simp [h]

/-- The state that `loopSt` finds holds before the first round, and one round leaves all of it as it was. -/
theorem loopSt_sound {S T d ρ F G} {f : St → Option St} (n : Nat) (i : Inv S d ρ F G)
    (h : loopSt f n S = some T) : Inv T d ρ F G ∧ ∃ A, f T = some A ∧ sub T A = true := by
  induction n generalizing S with
  | zero => simp [loopSt] at h
  | succ n ih =>
    simp only [loopSt] at h
    split at h <;> try contradiction
    rename_i A hA
    split at h
    · rename_i hsub; cases h; exact ⟨i, A, hA, hsub⟩
    · exact ih (i.shrink (fun x r h => by
          have h := (List.mem_filter.1 h).1
          exact ⟨h, (i.s x r h).1, fun p _ hp => ⟨hp, rfl⟩⟩)
          (fun e h => (List.mem_filter.1 h).1) fun p _ hp => ⟨hp, rfl⟩) h

theorem main_sound {P : List Fn} (hP : ∀ fn ∈ P, checkFn newRules P fn = true) :
    ∀ (fuel : Nat) (c : Stmt) (d : Nat) (S S' : St) (ρ : Sym → Nat) (F : Frame) (G : Glob),
      check newRules P F.regs.length d S c = some S' → WF ρ F d G → Inv S d ρ F G →
      Post S' d ρ F G (exec P fuel c F G) := by
  intro fuel
  induction fuel with
  | zero => intros; trivial
  | succ k ih =>
    intro c d S S' ρ F G hc w i
    cases c with
    | skip => simp [check] at hc; subst hc; exact ⟨i, rfl, fun _ _ => rfl, rfl, rfl⟩
    | seq a b =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i S1 h1
      have p1 := ih a d S S1 ρ F G h1 w i
      simp only [exec]
      cases he : exec P k a F G with
      | bad => rw [he] at p1; exact p1
      | fuel => trivial
      | ok F1 G1 =>
        rw [he] at p1
        obtain ⟨i1, n1, e1, b1, r1⟩ := p1
        have p2 := ih b d S1 S' ρ F1 G1 (by rw [r1]; exact hc) (w.keep n1 b1 r1) i1
        show Post S' d ρ F G (exec P k b F1 G1)
        cases h2 : exec P k b F1 G1 with
        | bad => rw [h2] at p2; exact p2
        | fuel => trivial
        | ok F2 G2 =>
          rw [h2] at p2
          obtain ⟨i2, n2, e2, b2, r2⟩ := p2
          exact ⟨i2, n2.trans n1, fun p hp => (e2 p (by rw [b1]; exact hp)).trans (e1 p hp),
            b2.trans b1, r2.trans r1⟩
    | ite a b =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i A B hA hB
      cases hc
      have hcoin : ∀ g, (coin G).2 = g → g.n = G.n ∧ g.ep = G.ep := by
        intro g hg; subst hg; unfold coin; split <;> exact ⟨rfl, rfl⟩
      have key : ∀ (T : St) (s : Stmt), check newRules P F.regs.length d S s = some T →
          (∀ F' G', Inv T d ρ F' G' → Inv (meet A B) d ρ F' G') → ∀ g, (coin G).2 = g →
          Post (meet A B) d ρ F G (exec P k s F g) := by
        intro T s hs hT g hg
        obtain ⟨gn, ge⟩ := hcoin g hg
        have p := ih s d S T ρ F g hs (w.keep gn rfl rfl)
          (i.glob (Nat.le_refl _) (by omega) fun p _ => by rw [ge])
        cases he : exec P k s F g with
        | bad => rw [he] at p; exact p
        | fuel => trivial
        | ok F1 G1 =>
          rw [he] at p
          obtain ⟨i1, n1, e1, b1, r1⟩ := p
          exact ⟨hT _ _ i1, n1.trans gn, fun p hp => by rw [e1 p hp, ge], b1, r1⟩
      have hmA : ∀ F' G', Inv A d ρ F' G' → Inv (meet A B) d ρ F' G' := fun F' G' j =>
        j.shrink (fun x r h => by
          have h := (List.mem_filter.1 h).1
          exact ⟨h, (j.s x r h).1, fun p _ hp => ⟨hp, rfl⟩⟩)
          (fun e h => (List.mem_filter.1 h).1) fun p _ hp => ⟨hp, rfl⟩
      have hmB : ∀ F' G', Inv B d ρ F' G' → Inv (meet A B) d ρ F' G' := fun F' G' j =>
        j.shrink (fun x r h => by
          have h := (List.mem_filter.1 h).2
          have h : (x, r) ∈ B.s := by simpa using h
          exact ⟨h, (j.s x r h).1, fun p _ hp => ⟨hp, rfl⟩⟩)
          (fun e h => by have h := (List.mem_filter.1 h).2; simpa using h) fun p _ hp => ⟨hp, rfl⟩
      simp only [exec]
      cases hco : coin G with
      | mk b0 g =>
        cases b0 with
        | true => exact key A a hA hmA g (by rw [hco])
        | false => exact key B b hB hmB g (by rw [hco])
    | loop a =>
      simp only [check] at hc
      obtain ⟨i, A, hA, hsub⟩ := loopSt_sound _ i hc
      clear hc
      have hc0 : check newRules P F.regs.length d S' (.loop a) = some S' := by
        simp only [check, loopSt, hA, hsub, if_true]
      have hcoin : (coin G).2.n = G.n ∧ (coin G).2.ep = G.ep := by
        unfold coin; split <;> exact ⟨rfl, rfl⟩
      simp only [exec]
      cases hco : coin G with
      | mk b0 g =>
        rw [hco] at hcoin
        obtain ⟨gn, ge⟩ := hcoin
        have ig : Inv S' d ρ F g := i.glob (Nat.le_refl _) (by simp at gn; omega) fun p _ => by
          simp at ge; rw [ge]
        simp at gn ge
        cases b0 with
        | false => exact ⟨ig, gn, fun p _ => by rw [ge], rfl, rfl⟩
        | true =>
          have p1 := ih a d S' A ρ F g hA (w.keep gn rfl rfl) ig
          simp only
          cases he : exec P k a F g with
          | bad => rw [he] at p1; exact p1
          | fuel => trivial
          | ok F1 G1 =>
            rw [he] at p1
            obtain ⟨i1, n1, e1, b1, r1⟩ := p1
            simp only [sub, Bool.and_eq_true, List.all_eq_true] at hsub
            have iS : Inv S' d ρ F1 G1 := by
              constructor
              · intro x r h
                exact i1.s x r (by simpa using hsub.1 _ h)
              · intro v o h
                have h1 := i1.w v o (by simpa using hsub.2 _ h)
                have h0 := i.w v o h
                cases o with
                | par j => exact h1
                | var x => exact ⟨h0.1, h1.2⟩
            have p2 := ih (.loop a) d S' S' ρ F1 G1 (by rw [r1]; exact hc0)
              (w.keep (n1.trans gn) b1 r1) iS
            simp only
            cases h2 : exec P k (.loop a) F1 G1 with
            | bad => rw [h2] at p2; exact p2
            | fuel => trivial
            | ok F2 G2 =>
              rw [h2] at p2
              obtain ⟨i2, n2, e2, b2, r2⟩ := p2
              exact ⟨i2, by omega, fun p hp => by
                rw [e2 p (by rw [b1]; exact hp), e1 p hp, ge], b2.trans b1, r2.trans r1⟩
    | new x r =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i hu
      cases hc
      obtain ⟨h1, h2, h3⟩ := usable_sound w hu
      simp only [exec, h1, h2, if_true]
      have := (i.set x (inScope_one h3) (a := .node G.fresh (ρ r) (G.ep (ρ r)) .leaf)
        ⟨Nat.le_of_eq top_one.symm, h2, rfl, trivial⟩).glob (G' := tick G) (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | copy x y r =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hy
      split at hc <;> try contradiction
      rename_i hu
      cases hc
      obtain ⟨h1, h2, h3⟩ := usable_sound w hu
      obtain ⟨v, hv, _⟩ := i.read hy
      simp only [exec, hv, h1, h2, if_true]
      have := (i.set x (inScope_one h3) (good_retag G.fresh v (Nat.le_of_eq top_one.symm) h2)).glob (G' := tick G)
        (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | copyV x y r =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hy
      split at hc <;> try contradiction
      rename_i hu
      cases hc
      obtain ⟨h1, h2, h3⟩ := usable_sound w hu
      obtain ⟨v, hv, _⟩ := i.readV hy
      simp only [exec, hv, h1, h2, if_true]
      have := (i.set x (inScope_one h3) (good_retag G.fresh v (Nat.le_of_eq top_one.symm) h2)).glob (G' := tick G)
        (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | move x y =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hy
      cases hc
      obtain ⟨v, hv, _, hg, hs⟩ := i.read hy
      simp only [exec, hv]
      exact ⟨(i.kill y none).set x hs hg, rfl, fun _ _ => rfl, rfl, rfl⟩
    | both x y z =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a b hy hz
      split at hc <;> try contradiction
      rename_i hyz
      cases hc
      obtain ⟨u, hu, _, hug, hus⟩ := i.read hy
      obtain ⟨v, hv, _, hvg, hvs⟩ := i.read hz
      simp only [exec, hu, hv, if_neg hyz]
      have hj := join_top (as := a) (bs := b) w
      have := (((i.kill y none).kill z none).set x (a := .pair G.fresh u v) (inScope_join hus hvs)
        ⟨hug.mono hj.1, hvg.mono hj.2⟩).glob (G' := tick G) (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | append x y =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a b hx hy
      split at hc <;> try contradiction
      rename_i hxy
      cases hc
      obtain ⟨u, hu, _, hug, hus⟩ := i.read hx
      obtain ⟨v, hv, _, hvg, hvs⟩ := i.read hy
      simp only [exec, hu, hv, if_neg hxy.1]
      have := ((i.kill y none).set x hus (good_append G.fresh hug
        (hvg.mono (outlivesAll_sound w hxy.2)))).glob (G' := tick G) (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | pop x y =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hy
      split at hc <;> try contradiction
      rename_i hxy
      cases hc
      obtain ⟨v, hv, _, hvg, hvs⟩ := i.read hy
      simp only [exec, hv, if_neg hxy]
      obtain ⟨g1, g2⟩ := good_pop G.fresh hvg
      have := ((i.set y hvs g2).set x hvs g1).glob (G' := tick G) (Nat.le_refl _) (Nat.le_refl _) fun _ _ => rfl
      exact ⟨this, rfl, fun _ _ => rfl, rfl, rfl⟩
    | use x =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hx
      cases hc
      obtain ⟨v, hv, _⟩ := i.read hx
      simp only [exec, hv]
      exact ⟨i, rfl, fun _ _ => rfl, rfl, rfl⟩
    | drop x =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hx
      cases hc
      obtain ⟨v, hv, _⟩ := i.read hx
      simp only [exec, hv]
      exact ⟨i.kill x none, rfl, fun _ _ => rfl, rfl, rfl⟩
    | view v x =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hx
      cases hc
      obtain ⟨u, hu, he, _⟩ := i.read hx
      simp only [exec, hu]
      exact ⟨i.setView v ⟨has_iff.2 ⟨a, look_mem hx⟩, u, he, rfl⟩, rfl, fun _ _ => rfl, rfl, rfl⟩
    | useV v =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i a hx
      cases hc
      obtain ⟨u, hu, _⟩ := i.readV hx
      simp only [exec, hu]
      exact ⟨i, rfl, fun _ _ => rfl, rfl, rfl⟩
    | region a =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i A hA
      cases hc
      have wn := w.n
      have wp := w.pos
      simp only [exec]
      generalize hG1 : ({ G with n := G.n + 1, fresh := G.fresh + 1, ep := fun p => if p = G.n then G.fresh else G.ep p } : Glob) = G1
      have n1 : G1.n = G.n + 1 := by rw [← hG1]
      have e1 : ∀ p, p < G.n → G1.ep p = G.ep p := by
        intro p hp; rw [← hG1]; simp; omega
      have w1 : WF ρ F (d+1) G1 := ⟨w.pos, by omega, w.heap, w.loc, w.reg, w.outer, w.arg⟩
      have p1 := ih a (d+1) S A ρ F G1 hA w1 (i.glob (by omega) (by omega) e1)
      cases he : exec P k a F G1 with
      | bad => rw [he] at p1; exact p1
      | fuel => trivial
      | ok F2 G2 =>
        rw [he] at p1
        obtain ⟨i2, n2, e2, b2, r2⟩ := p1
        refine ⟨?_, by simp; omega, fun p hp => ?_, b2, r2⟩
        · apply i2.shrink
          · intro x r h
            obtain ⟨h1, h2⟩ := List.mem_filter.1 h
            have hs := (i2.s x r h1).1
            have hd : inScopeAll d r := by
              intro q hq
              have h2 := List.all_eq_true.1 h2 q hq
              cases q with
              | loc j => simp [outlives] at h2; simp [inScope]; omega
              | _ => trivial
            have := w.top_lt hd
            exact ⟨h1, hd, fun p hp _ => ⟨by simp; omega, rfl⟩⟩
          · exact fun e h => h
          · intro p hp _
            exact ⟨by simp; omega, rfl⟩
        · simp; rw [e2 p hp, e1 p (by omega)]
    | reset j =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i hj
      simp only [newRules, if_true] at hc
      cases hc
      have wn := w.n
      have wp := w.pos
      simp only [exec]
      refine ⟨?_, rfl, fun p hp => by simp; omega, rfl, rfl⟩
      apply i.shrink
      · intro x r h
        obtain ⟨h1, h2⟩ := List.mem_filter.1 h
        refine ⟨h1, (i.s x r h1).1, fun p hp hn => ⟨hn, ?_⟩⟩
        have : top ρ r ≤ F.base + j - 1 := by
          apply top_le
          intro q hq
          have h2 := List.all_eq_true.1 h2 q hq
          cases q with
          | loc m => simp [outlives] at h2; rw [w.loc]; omega
          | heap => have := w.outer .heap (by simp); omega
          | dest => have := w.outer .dest (by simp); omega
          | arg m => have := w.outer (.arg m) (by simp); omega
          | reg m => have := w.outer (.reg m) (by simp); omega
        simp; omega
      · exact fun e h => h
      · intro p hp hn
        exact ⟨hn, by simp; omega⟩
    | resetP j => simp [check, newRules] at hc
    | call f bys ins vws regs res =>
      simp only [check] at hc
      split at hc <;> try contradiction
      rename_i fn hf
      split at hc <;> try contradiction
      rename_i bs is os hbs his hos
      split at hc <;> try contradiction
      rename_i dst hdst
      split at hc <;> try contradiction
      rename_i hcond
      simp only [Bool.and_eq_true, decide_eq_true_eq] at hcond
      obtain ⟨⟨⟨⟨⟨⟨⟨lb, li⟩, lv⟩, lr⟩, hdis⟩, hfree⟩, hflow⟩, hregs⟩ := hcond
      have hsd := sameDest_all (R := newRules) rfl hdst
      have hmem : fn ∈ P := List.mem_of_getElem? hf
      have hfn := hP fn hmem
      -- arguments can be read
      obtain ⟨bv, hbv⟩ := all?_ex (f := read F G) (as := bys) fun x hx => by
        obtain ⟨r, _, hr⟩ := all?_mem hbs hx
        obtain ⟨a, ha, _⟩ := i.read hr; exact ⟨a, ha⟩
      obtain ⟨iv, hiv⟩ := all?_ex (f := read F G) (as := ins) fun x hx => by
        obtain ⟨r, _, hr⟩ := all?_mem his hx
        obtain ⟨a, ha, _⟩ := i.read hr; exact ⟨a, ha⟩
      obtain ⟨vv, hvv⟩ := all?_ex (f := readV F G) (as := vws) fun x hx => by
        obtain ⟨r, _, hr⟩ := all?_mem hos hx
        obtain ⟨a, ha, _⟩ := i.readV hr; exact ⟨a, ha⟩
      obtain ⟨rp, hrp⟩ := all?_ex (f := evalS F) (as := regs) fun x hx => by
        have := List.all_eq_true.1 hregs x hx
        exact ⟨_, (usable_sound w this).1⟩
      obtain ⟨lbv, gbv⟩ := all?_get hbv
      obtain ⟨liv, giv⟩ := all?_get hiv
      obtain ⟨lvv, gvv⟩ := all?_get hvv
      obtain ⟨lrp, grp⟩ := all?_get hrp
      obtain ⟨lbs, gbs⟩ := all?_get hbs
      obtain ⟨lis, gis⟩ := all?_get his
      -- no borrowed container is passed for change or moved
      have hown : vws.any (ownerIn F (bys ++ ins)) = false := by
        rw [List.any_eq_false]
        intro v hv
        obtain ⟨o, ho, hlo⟩ := all?_mem hos hv
        have hfo := List.all_eq_true.1 hfree o ho
        have hw := i.w v o (look_mem hlo)
        cases o with
        | par j => simp [ownerIn, hw.1]
        | var x =>
          obtain ⟨_, a, _, h2⟩ := hw
          simp [ownerFree] at hfo
          simp [ownerIn, h2, hfo]
      have wn := w.n
      have wp := w.pos
      -- meaning of the callee's static regions
      let ρ' : Sym → Nat := fun s => match s with
        | .heap => 0
        | .dest => posOf (top ρ) (G.n - 1) dst
        | .arg j => posOf (top ρ) 0 bs[j]?
        | .reg j => posOf id 0 rp[j]?
        | .loc m => G.n + m
      have hbsSc : ∀ (j : Nat) (a : List Sym), bs[j]? = some a → top ρ a < G.n := by
        intro j a hj
        obtain ⟨x, _, hx⟩ := all?_mem' hbs (List.mem_of_getElem? hj)
        obtain ⟨_, _, _, _, hs⟩ := i.read hx; exact w.top_lt hs
      have hdstSc : ∀ a, dst = some a → inScopeAll d a ∧ ∀ x ∈ ins, look S.s x = some a := by
        intro a ha
        rcases hsd with ⟨_, h2⟩ | ⟨b, h1, h2, h3⟩
        · rw [h2] at ha; cases ha
        · rw [h1] at ha
          have hba : b = a := by simpa using ha
          subst hba
          have hx : ∀ x ∈ ins, look S.s x = some b := by
            intro x hx
            obtain ⟨r, hr, hl⟩ := all?_mem his hx
            rw [h3 r hr] at hl; exact hl
          refine ⟨?_, hx⟩
          cases is with
          | nil => exact absurd rfl h2
          | cons c cs =>
            obtain ⟨x, _, hl⟩ := all?_mem' his (b := c) (by simp)
            obtain ⟨_, _, _, _, hs⟩ := i.read hl
            rw [← h3 c (by simp)]; exact hs
      have hrpSc : ∀ (j p : Nat), rp[j]? = some p → p < G.n := by
        intro j p hj
        obtain ⟨r, hr, he⟩ := all?_mem' hrp (List.mem_of_getElem? hj)
        obtain ⟨h1, h2, _⟩ := usable_sound w (List.all_eq_true.1 hregs r hr)
        rw [h1] at he; cases he; exact h2
      let F1 : Frame := {
            env := fun x => (bv ++ iv)[x]?
            vw := fun v => if v < vv.length then some (.par v) else none
            pv := fun j => vv[j]?
            regs := rp
            base := G.n }
      have w1 : WF ρ' F1 0 G := by
        refine ⟨by show 0 < G.n; omega, rfl, rfl, fun _ => rfl, ?_, ?_, ?_⟩
        · intro j p hj
          show posOf id 0 rp[j]? = p
          have hj : rp[j]? = some p := hj
          rw [hj]; rfl
        · intro s hs
          show ρ' s < G.n
          cases s with
          | heap => show 0 < G.n; omega
          | loc m => exact absurd rfl (hs m)
          | dest =>
            show posOf (top ρ) (G.n - 1) dst < G.n
            cases hd : dst with
            | none => simp [posOf]; omega
            | some a => exact w.top_lt (hdstSc a hd).1
          | arg j =>
            show posOf (top ρ) 0 bs[j]? < G.n
            cases hd : bs[j]? with
            | none => simp [posOf]; omega
            | some a => exact hbsSc j a hd
          | reg j =>
            show posOf id 0 rp[j]? < G.n
            cases hd : rp[j]? with
            | none => simp [posOf]; omega
            | some p => exact hrpSc j p hd
        · intro j
          show posOf (top ρ) 0 bs[j]? ≤
            posOf (top ρ) (G.n - 1) dst
          cases hd : bs[j]? with
          | none => simp [posOf]
          | some a =>
            cases hd2 : dst with
            | none => have := hbsSc j a hd; simp [posOf]; omega
            | some b =>
              rw [hd2] at hflow
              simp [flowOk, newRules] at hflow
              exact outlivesAll_sound w (hflow a (List.mem_of_getElem? hd))
      have hdstEq : ∀ a, dst = some a → ρ' .dest = top ρ a := by
        intro a ha
        show posOf (top ρ) (G.n - 1) dst = top ρ a
        rw [ha]; rfl
      have i1 : Inv (startSt fn) 0 ρ' F1 G := by
        constructor
        · intro x r h
          simp only [startSt, List.mem_append, List.mem_map, List.mem_range] at h
          rcases h with ⟨j, hj, he⟩ | ⟨j, hj, he⟩
          · injection he with q1 q2; subst q2; subst q1
            refine ⟨inScope_one trivial, ?_⟩
            have hx : j < bys.length := by omega
            have hxx := List.getElem?_eq_getElem hx
            obtain ⟨v, h1, h2⟩ := gbv j _ hxx
            obtain ⟨r, h3, h4⟩ := gbs j _ hxx
            obtain ⟨a, h5, _, h6, _⟩ := i.read h4
            rw [h2] at h5; cases h5
            refine ⟨v, ?_, ?_⟩
            · show (bv ++ iv)[j]? = some v
              rw [List.getElem?_append_left (by omega)]; exact h1
            · rw [top_one]; show Good G (posOf (top ρ) 0 bs[j]?) v
              rw [h3]; exact h6
          · injection he with q1 q2; subst q2; subst q1
            refine ⟨inScope_one trivial, ?_⟩
            have hx : j < ins.length := by omega
            have hxx := List.getElem?_eq_getElem hx
            obtain ⟨v, h1, h2⟩ := giv j _ hxx
            refine ⟨v, ?_, ?_⟩
            · show (bv ++ iv)[fn.nby + j]? = some v
              rw [List.getElem?_append_right (by omega)]
              rw [show fn.nby + j - bv.length = j by omega]; exact h1
            · rcases hsd with ⟨h3, _⟩ | ⟨b, h3, _, _⟩
              · rw [h3] at lis; simp at lis; omega
              · rw [top_one, hdstEq b h3]
                obtain ⟨a, h5, _, h6, _⟩ := i.read ((hdstSc b h3).2 _ (List.getElem_mem hx))
                rw [h2] at h5; cases h5; exact h6
        · intro v o h
          simp only [startSt, List.mem_map, List.mem_range] at h
          obtain ⟨j, hj, he⟩ := h
          injection he with q1 q2; subst q2; subst q1
          have hx : j < vws.length := by omega
          obtain ⟨a, h1, h2⟩ := gvv j _ (List.getElem?_eq_getElem hx)
          obtain ⟨o, _, h3⟩ := all?_mem hos (List.getElem_mem hx)
          obtain ⟨a', h4, h5⟩ := i.readV h3
          rw [h2] at h4; cases h4
          refine ⟨?_, a, h1, good_of_live h5⟩
          show (if j < vv.length then some (RView.par j) else none) = _
          rw [if_pos (by omega)]
      -- run the callee
      unfold checkFn at hfn
      split at hfn <;> try contradiction
      rename_i T hT
      simp only [Bool.and_eq_true] at hfn
      obtain ⟨hins, hret⟩ := hfn
      have lrp' : fn.nreg = F1.regs.length := by show fn.nreg = rp.length; omega
      rw [lrp'] at hT
      have p1 := ih fn.body 0 (startSt fn) T ρ' F1 G hT w1 i1
      simp only [exec, hf, hdis, hown, hbv, hiv, hvv, hrp]
      simp only [Bool.not_false, Bool.and_self, Bool.true_eq_false, if_false]
      cases he : exec P k fn.body F1 G with
      | bad => rw [he] at p1; exact p1
      | fuel => trivial
      | ok F2 G2 =>
        rw [he] at p1
        obtain ⟨i2, n2, e2, b2, r2⟩ := p1
        have e2 : ∀ p, p < G.n → G2.ep p = G.ep p := e2
        have b2 : F2.base = G.n := b2
        have w2 := w1.keep (F' := F2) (G' := G2) n2 b2 r2
        -- every `inout` argument is still a good value
        have hin : ∀ j, j < ins.length → ∃ a, read F2 G2 (bys.length + j) = some a ∧
            F2.env (bys.length + j) = some a ∧ Good G2 (ρ' .dest) a := by
          intro j hj
          have h1 := List.all_eq_true.1 hins j (by simp; omega)
          split at h1 <;> try contradiction
          rename_i a ha
          rw [← lb] at ha
          obtain ⟨v, h3, h4, h5, _⟩ := i2.read ha
          exact ⟨v, h3, h4, h5.mono (by have := outlivesAll_sound w2 h1; rwa [top_one] at this)⟩
        have hall : ((List.range ins.length).all fun j =>
            (read F2 G2 (bys.length + j)).isSome) = true := by
          rw [List.all_eq_true]
          intro j hj
          obtain ⟨a, h1, _⟩ := hin j (by simpa using hj)
          rw [h1]; rfl
        -- the caller's state after the call, before the result is stored
        let K : St := afterSt S dst bys ins
        have iG : Inv S d ρ F G2 := i.glob (Nat.le_refl _) (by omega) e2
        have iK : Inv K d ρ { F with env := afterEnv F F2 bys ins } G2 := by
          have ia := iG.killAll bys (fun x => if bys.contains x then none else F.env x) (by
            intro y hy; simp [hy])
          rcases hsd with ⟨h1, h2⟩ | ⟨b, h1, _, _⟩
          · have hnil : ins = [] := by
              rw [h1] at lis; simp at lis; exact List.eq_nil_of_length_eq_zero lis.symm
            have : afterEnv F F2 bys ins = fun x => if bys.contains x then none else F.env x := by
              funext x; rw [hnil]; simp [afterEnv]
            rw [this]; show Inv (afterSt S dst bys ins) _ _ _ _
            rw [h2]; exact ia
          · show Inv (afterSt S dst bys ins) _ _ _ _
            rw [h1]
            refine ia.setAll (hdstSc b h1).1 ins (afterEnv F F2 bys ins) ?_ ?_
            · intro y hy
              simp only [afterEnv, findIdx?_no hy]
            · intro x hx
              have hnb := distinct_append hdis x hx
              obtain ⟨j, hj⟩ := findIdx?_ex hx
              have hj' := findIdx?_some hj
              have hlt := (List.getElem?_eq_some_iff.1 hj').1
              obtain ⟨a, _, h3, h4⟩ := hin j hlt
              refine ⟨a, ?_, ?_⟩
              · simp only [afterEnv, not_contains hnb, hj]; exact h3
              · rw [← hdstEq b h1]; exact h4
        simp only [hall, Bool.true_eq_false, if_false]
        cases hr : fn.ret with
        | none =>
          rw [hr] at hc
          cases hc
          exact ⟨iK, n2, fun p hp => e2 p (by omega), rfl, rfl⟩
        | own x src =>
          rw [hr] at hc hret
          simp only at hc
          split at hc <;> try contradiction
          rename_i r hmr
          cases hc
          simp only [retOk] at hret
          split at hret <;> try contradiction
          rename_i a ha
          simp only [Bool.and_eq_true, decide_eq_true_eq] at hret
          obtain ⟨⟨ho, hx⟩, _⟩ := hret
          obtain ⟨v, h3, h4, h5, _⟩ := i2.read ha
          have hle := outlivesAll_sound w2 ho
          have hone : ∀ src r, mapRet dst bs regs src = some r → ρ' src ≤ top ρ r ∧ inScopeAll d r := by
            intro src r hmr
            cases src with
            | heap => simp [mapRet] at hmr; subst hmr; exact ⟨Nat.zero_le _, inScope_one trivial⟩
            | dest => simp [mapRet] at hmr; exact ⟨Nat.le_of_eq (hdstEq r hmr), (hdstSc r hmr).1⟩
            | loc m => simp [mapRet] at hmr
            | arg j =>
              simp only [mapRet] at hmr
              refine ⟨?_, ?_⟩
              · show posOf (top ρ) 0 bs[j]? ≤ top ρ r
                rw [hmr]; exact Nat.le_refl _
              · obtain ⟨y, _, hy⟩ := all?_mem' hbs (List.mem_of_getElem? hmr)
                obtain ⟨_, _, _, _, hs⟩ := i.read hy; exact hs
            | reg j =>
              simp only [mapRet, Option.map_eq_some_iff] at hmr
              obtain ⟨q, hq, he⟩ := hmr
              subst he
              obtain ⟨p, h6, h7⟩ := grp j q hq
              obtain ⟨h8, _, h9⟩ := usable_sound w (List.all_eq_true.1 hregs q (List.mem_of_getElem? hq))
              rw [h8] at h7; cases h7
              refine ⟨?_, inScope_one h9⟩
              show posOf id 0 rp[j]? ≤ top ρ [q]
              rw [h6, top_one]; exact Nat.le_refl _
          have hmany : ∀ srcs r, mapRets dst bs regs srcs = some r → top ρ' srcs ≤ top ρ r ∧ inScopeAll d r := by
            intro srcs
            induction srcs with
            | nil => intro r h; simp [mapRets] at h
            | cons c cs ihs =>
              intro r h
              cases cs with
              | nil => rw [top_one]; exact hone c r h
              | cons c2 cs2 =>
                simp only [mapRets] at h
                split at h <;> try contradiction
                rename_i q1 q2 g1 g2
                cases h
                obtain ⟨a1, a2⟩ := hone c q1 g1
                obtain ⟨b1, b2⟩ := ihs q2 g2
                have hj := join_top (as := q1) (bs := q2) w
                refine ⟨?_, inScope_join a2 b2⟩
                show max (ρ' c) (top ρ' (c2 :: cs2)) ≤ _
                omega
          have hsrc := hmany _ _ hmr
          have hnx : ¬ (bys.length ≤ x ∧ x < bys.length + ins.length) := by omega
          simp only [h3, if_neg hnx]
          exact ⟨iK.set res hsrc.2 (h5.mono (Nat.le_trans hle hsrc.1)), n2,
            fun p hp => e2 p (by omega), rfl, rfl⟩
        | view v j =>
          rw [hr] at hc hret
          simp only at hc
          split at hc <;> try contradiction
          rename_i u hu
          split at hc <;> try contradiction
          rename_i o ho
          cases hc
          simp only [retOk] at hret
          split at hret <;> try contradiction
          rename_i o' ho'
          simp only [decide_eq_true_eq] at hret
          subst hret
          have h1 := (i2.w v _ (look_mem ho')).1
          simp only [h1, hu]
          obtain ⟨o2, h2, h3⟩ := all?_mem hos (List.mem_of_getElem? hu)
          rw [ho] at h3; cases h3
          have hne := ownerFree_ne (List.all_eq_true.1 hfree o h2)
          have hmK : (u, o) ∈ K.w := by
            have hk := mem_killAll (look_mem ho) (xs := bys) fun x hx => hne x (by simp [hx])
            show (u, o) ∈ (afterSt S dst bys ins).w
            cases dst with
            | none => exact hk
            | some a => exact mem_setAll hk fun x hx => hne x (by simp [hx])
          exact ⟨iK.setView res (iK.w u o hmK), n2, fun p hp => e2 p (by omega), rfl, rfl⟩

/-- If the checker accepts a program, no run of it, for any choice of branches and
    loop counts and for any length of time, ever reaches freed memory. -/
theorem accepted_programs_are_safe (P : List Fn) (h : checkProg newRules P = true) :
    ∀ (fuel : Nat) (orc : List Bool), run P fuel orc ≠ .bad := by
  intro fuel orc
  simp only [checkProg, Bool.and_eq_true, List.all_eq_true] at h
  obtain ⟨hP, hm⟩ := h
  unfold run
  split at hm <;> try contradiction
  rename_i m hm0
  have hmem : m ∈ P := List.mem_of_getElem? hm0
  have hfn := hP m hmem
  simp only [isMain, Bool.and_eq_true, decide_eq_true_eq] at hm
  obtain ⟨⟨⟨h1, h2⟩, h3⟩, h4⟩ := hm
  unfold checkFn at hfn
  split at hfn <;> try contradiction
  rename_i T hT
  let ρ : Sym → Nat := fun s => match s with | .loc k => 1 + k | _ => 0
  have w : WF ρ startF 0 (startG orc) := by
    refine ⟨by simp [startF], rfl, rfl, fun _ => rfl, ?_, ?_, fun _ => Nat.le_refl _⟩
    · intro i p hp; simp [startF] at hp
    · intro s hs
      cases s with
      | loc k => exact absurd rfl (hs k)
      | _ => simp [ρ, startF]
  have i : Inv (startSt m) 0 ρ startF (startG orc) := by
    constructor
    · intro x r hx; simp [startSt, h1, h2] at hx
    · intro v o hv; simp [startSt, h3] at hv
  have p := main_sound hP fuel m.body 0 (startSt m) T ρ startF (startG orc)
    (by rw [h4] at hT; exact hT) w i
  intro hb
  rw [hb] at p
  exact p

#print axioms accepted_programs_are_safe
end Gijk
