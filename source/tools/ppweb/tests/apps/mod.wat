(module
  (import "env" "log" (func $log (param i32)))
  (import "env" "twice" (func $twice (param f64) (result f64)))
  (memory (export "memory") 1)
  (data (i32.const 16) "Ciao da WebAssembly")
  (global (export "answer") i32 (i32.const 42))
  (func (export "add") (param i32 i32) (result i32) local.get 0 local.get 1 i32.add)
  (func $fib (export "fib") (param i32) (result i32)
    local.get 0 i32.const 2 i32.lt_s
    if (result i32) local.get 0
    else local.get 0 i32.const 1 i32.sub call $fib local.get 0 i32.const 2 i32.sub call $fib i32.add end)
  (func (export "mul64") (param i64 i64) (result i64) local.get 0 local.get 1 i64.mul)
  (func (export "callHost") (param i32) (result f64) local.get 0 call $log f64.const 1.25 call $twice)
  (func (export "upper") (param i32 i32) (local i32)
    (loop $l
      (if (i32.lt_u (local.get 2) (local.get 1))
        (then
          (local.set 0 (local.get 0))
          (i32.store8 (i32.add (i32.const 16) (local.get 2))
            (i32.sub (i32.load8_u (i32.add (i32.const 16) (local.get 2)))
                     (select (i32.const 32) (i32.const 0)
                       (i32.and (i32.ge_u (i32.load8_u (i32.add (i32.const 16) (local.get 2))) (i32.const 97))
                                (i32.le_u (i32.load8_u (i32.add (i32.const 16) (local.get 2))) (i32.const 122))))))
          (local.set 2 (i32.add (local.get 2) (i32.const 1)))
          (br $l)))))
  (func (export "boom") unreachable)
)
