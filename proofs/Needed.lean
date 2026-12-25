import Model
/-
  Each new rule is needed: turn one off and the checker accepts a program that
  touches freed memory. Lean computes these results; nothing here is assumed.
-/
namespace Gijk
def bits := [true, true, true, false]

/-- keep(names: inout List<String>, s: String): names.append(s).  s is variable 0, names is 1. -/
def keepFn : Fn := ⟨1, 1, 0, 0, .append 1 0, .none⟩

/-- v8.2 has no rule for region-bound arguments of a call. -/
def hole : List Fn := [⟨0,0,0,0, .region (.seq (.new 0 (.loc 0)) (.seq
  (.region (.seq (.new 1 (.loc 1)) (.call 1 [1] [0] [] [] 9))) (.use 0))), .none⟩, keepFn]
theorem flow_needed : checkProg { newRules with flow := false } hole = true ∧
    isBad (run hole 50 bits) = true ∧ checkProg newRules hole = false := by decide

/-- Two `inout` lists from different regions; the callee moves an item from one to the other. -/
def twoDest : List Fn := [⟨0,0,0,0, .region (.seq (.new 0 (.loc 0)) (.seq
  (.region (.seq (.new 1 (.loc 1)) (.seq (.new 2 (.loc 1)) (.seq (.append 1 2)
    (.call 1 [] [0,1] [] [] 9))))) (.use 0))), .none⟩,
  ⟨0,2,0,0, .seq (.pop 5 1) (.append 0 5), .none⟩]
theorem oneDest_needed : checkProg { newRules with oneDest := false } twoDest = true ∧
    isBad (run twoDest 50 bits) = true ∧ checkProg newRules twoDest = false := by decide

/-- The callee resets a region that was only lent to it. -/
def lentReset : List Fn := [⟨0,0,0,0, .region (.seq (.new 0 (.loc 0)) (.seq
  (.call 1 [] [] [] [.loc 0] 9) (.use 0))), .none⟩, ⟨0,0,0,1, .resetP 0, .none⟩]
theorem ownerReset_needed : checkProg { newRules with ownerReset := false } lentReset = true ∧
    isBad (run lentReset 50 bits) = true ∧ checkProg newRules lentReset = false := by decide

/-- A list in an inner region holds an item from the region being reset. -/
def innerHolds : List Fn := [⟨0,0,0,0, .region (.region (.seq (.new 0 (.loc 1)) (.seq
  (.new 1 (.loc 0)) (.seq (.append 0 1) (.seq (.reset 0) (.use 0)))))), .none⟩]
theorem deepReset_needed : checkProg { newRules with deepReset := false } innerHolds = true ∧
    isBad (run innerHolds 50 bits) = true ∧ checkProg newRules innerHolds = false := by decide

/-- The checker is not vacuous: this program loops, calls, views, returns from a region and resets. -/
def useful : List Fn := [⟨0,0,0,0, .region (.seq (.new 0 (.loc 0)) (.seq
   (.loop (.region (.seq (.new 1 (.loc 1)) (.seq (.view 0 1)
     (.seq (.call 1 [] [] [0] [.loc 0] 2) (.call 2 [2] [0] [] [] 9))))))
   (.seq (.view 3 0) (.seq (.useV 3) (.seq (.use 0) (.seq (.reset 0) (.seq (.new 0 (.loc 0)) (.use 0)))))))), .none⟩,
  ⟨0,0,1,1, .copyV 0 0 (.reg 0), .own 0 [.reg 0]⟩, keepFn]
def finishes : Res → Bool | .ok _ _ => true | _ => false
theorem useful_accepted : checkProg newRules useful = true ∧ finishes (run useful 60 bits) = true := by decide
/-- `from a, b`: pair(a, b) holds both of them, so the result ends with the shorter-lived one. Variable 0 lives in the
    outer region and 1 in the inner one. Using the result in the inner region is fine, after it is not. -/
def bothFn : Fn := ⟨2, 0, 0, 0, .both 2 0 1, .own 2 [.arg 0, .arg 1]⟩
def twoSources (f : Fn) (inside after : Stmt) : List Fn := [⟨0,0,0,0, .region (.seq (.new 0 (.loc 0)) (.seq
  (.region (.seq (.new 1 (.loc 1)) (.seq (.call 1 [0,1] [] [] [] 2) inside))) after)), .none⟩, f]
theorem two_sources : checkProg newRules (twoSources bothFn (.use 2) .skip) = true ∧
    checkProg newRules (twoSources bothFn .skip (.use 2)) = false ∧
    isBad (run (twoSources bothFn .skip (.use 2)) 50 bits) = true := by decide

/-- Naming only one of the two sources is rejected in the function itself. -/
theorem both_sources_needed : checkFn newRules [] bothFn = true ∧
    checkFn newRules [] { bothFn with ret := .own 2 [.arg 0] } = false := by decide
#print axioms two_sources
#print axioms flow_needed
#print axioms useful_accepted
end Gijk
