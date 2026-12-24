/-
  Gijk handles: a handle finds the object it was made for, or nothing.
  Slots are reused, generation numbers are bounded (u32 in practice), and a slot
  whose generation reaches `max` is retired.
-/
namespace Gijk.Pool

structure Slot where
  gen : Nat
  val : Option Nat                     -- the unique id of the object stored here

structure Handle where
  idx : Nat
  gen : Nat

/-- The pool, plus a record of every handle ever given out and for which object. -/
structure Pool where
  slots : List Slot
  issued : List (Handle × Nat)

def get (p : Pool) (h : Handle) : Option Nat :=
  match p.slots[h.idx]? with
  | some s => if s.gen = h.gen then s.val else none
  | none => none

inductive Step (max : Nat) : Pool → Pool → Prop
  | insertNew (p : Pool) (id : Nat) : 1 < max →
      Step max p ⟨p.slots ++ [⟨1, some id⟩], (⟨p.slots.length, 1⟩, id) :: p.issued⟩
  | insertReuse (p : Pool) (i g id : Nat) : p.slots[i]? = some ⟨g, none⟩ → g < max →
      Step max p ⟨p.slots.set i ⟨g, some id⟩, (⟨i, g⟩, id) :: p.issued⟩
  | remove (p : Pool) (h : Handle) (v : Nat) : get p h = some v →
      Step max p ⟨p.slots.set h.idx ⟨h.gen + 1, none⟩, p.issued⟩

inductive Reach (max : Nat) : Pool → Prop
  | empty : Reach max ⟨[], []⟩
  | step {p q} : Reach max p → Step max p q → Reach max q

structure Inv (max : Nat) (p : Pool) : Prop where
  hist : ∀ (h : Handle) (v : Nat), (h, v) ∈ p.issued → ∃ s : Slot, p.slots[h.idx]? = some s ∧
    (h.gen < s.gen ∨ (h.gen = s.gen ∧ s.val = some v))
  bound : ∀ (i : Nat) (s : Slot), p.slots[i]? = some s → s.gen ≤ max ∧ (s.val ≠ none → s.gen < max)

theorem inv_step {max : Nat} {p q : Pool} (i : Inv max p) (st : Step max p q) : Inv max q := by
  cases st with
  | insertNew id hm =>
    constructor
    · intro h v hv
      simp only [List.mem_cons] at hv
      rcases hv with hv | hv
      · cases hv; exact ⟨⟨1, some id⟩, by simp, .inr ⟨rfl, rfl⟩⟩
      · obtain ⟨s, h1, h2⟩ := i.hist h v hv
        have := (List.getElem?_eq_some_iff.1 h1).1
        exact ⟨s, by simp only; rw [List.getElem?_append_left this]; exact h1, h2⟩
    · intro j s hs
      simp only [List.getElem?_append] at hs
      split at hs
      · exact i.bound j s hs
      · cases hj : j - p.slots.length with
        | zero => rw [hj] at hs; simp at hs; subst hs; exact ⟨by simp; omega, fun _ => hm⟩
        | succ n => rw [hj] at hs; simp at hs
  | insertReuse k g id hk hg =>
    have hlt := (List.getElem?_eq_some_iff.1 hk).1
    constructor
    · intro h v hv
      simp only [List.mem_cons] at hv
      rcases hv with hv | hv
      · cases hv; exact ⟨⟨g, some id⟩, by simp [hlt], .inr ⟨rfl, rfl⟩⟩
      · obtain ⟨s, h1, h2⟩ := i.hist h v hv
        by_cases e : k = h.idx
        · rw [← e, hk] at h1; cases h1
          refine ⟨⟨g, some id⟩, by simp [← e, hlt], ?_⟩
          rcases h2 with h2 | h2
          · exact .inl h2
          · simp at h2
        · exact ⟨s, by simp [List.getElem?_set, e, h1], h2⟩
    · intro j s hs
      by_cases e : k = j
      · subst e; simp [hlt] at hs; subst hs; exact ⟨by simp; omega, fun _ => hg⟩
      · simp [List.getElem?_set, e] at hs; exact i.bound j s hs
  | remove h v hg =>
    unfold get at hg
    split at hg <;> try contradiction
    rename_i s hs
    split at hg <;> try contradiction
    rename_i hgen
    have hlt := (List.getElem?_eq_some_iff.1 hs).1
    have hb := (i.bound _ _ hs).2 (by rw [hg]; simp)
    constructor
    · intro h' v' hv
      obtain ⟨s', h1, h2⟩ := i.hist h' v' hv
      by_cases e : h.idx = h'.idx
      · rw [← e, hs] at h1; cases h1
        exact ⟨⟨h.gen + 1, none⟩, by simp [← e, hlt], .inl (by simp; omega)⟩
      · exact ⟨s', by simp [List.getElem?_set, e, h1], h2⟩
    · intro j s' hs'
      by_cases e : h.idx = j
      · subst e; simp [hlt] at hs'; subst hs'; exact ⟨by simp; omega, by simp⟩
      · simp [List.getElem?_set, e] at hs'; exact i.bound j s' hs'

theorem reach_inv {max : Nat} {p : Pool} (r : Reach max p) : Inv max p := by
  induction r with
  | empty => constructor <;> simp
  | step _ s ih => exact inv_step ih s

/-- However slots are reused, a handle never finds a different object. -/
theorem handle_is_exact {max : Nat} {p : Pool} {h : Handle} {v : Nat} (r : Reach max p) (hi : (h, v) ∈ p.issued) :
    get p h = none ∨ get p h = some v := by
  obtain ⟨s, h1, h2⟩ := (reach_inv r).hist h v hi
  unfold get; rw [h1]
  rcases h2 with h2 | ⟨h2, h3⟩
  · left; simp; intro e; omega
  · right; simp [h2, h3]

/-- Generation numbers never pass `max`, so a u32 cannot wrap. -/
theorem generation_bounded {max : Nat} {p : Pool} {i : Nat} {s : Slot} (r : Reach max p) (h : p.slots[i]? = some s) :
    s.gen ≤ max := ((reach_inv r).bound i s h).1

#print axioms handle_is_exact
end Gijk.Pool
