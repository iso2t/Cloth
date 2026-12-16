// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cstddef>
#include <gtest/gtest.h>
#include <string>

#include <cde/cloth_diagnostic.hpp>
#include <cde/diagnostic_code.hpp>
#include <semantic/target_layout.hpp>

#include "checked_program_test.hpp"

namespace cloth::test {
	namespace {
		using Code = cde::DiagnosticCode;

		TEST (SemanticStorageReferences, RequiresExactWritableStorage) {
			const std::string bump = "fn bump(int& n) { n++; } ";
			for (const char *body : { "bump(1 + 2);", "int n := 2; bump(n);", "int<12> n = 2; bump(n);", "int n = { return 2; }; bump(n);",
			                          "int n { .constraint = 0..3 } := 2; bump(n);", "int? n = 2; bump(n);", "int n = 2; def v = *n;",
			                          "int n := 2; int& r = n;", "int n { .constraint = 0..3 } := 2; def p = &n; bump(*p);" })
				expectError(bump + "fn run() { " + body + " }", Code::InvalidStorageReference);
			expectError(bump + "fn run() { def f = bump; }", Code::FunctionValue);
			EXPECT_NO_THROW(checkSource("fn reset(int& n) { n = 9; n = 1; } fn run() { int n { .constraint = 0..3 } = 1; reset(n); }"));
			expectError("fn run() { int n = 1; int copy, int& alias = n, n; }", Code::InvalidStorageReference);
			expectError("fn run() { for (int& n <- [1, 2]) {} }", Code::InvalidStorageReference);
			expectError("fn run() { int n = 2; def p := &n; p = &n; }", Code::ImmutableBinding);
		}

		TEST (SemanticStorageReferences, WritesThroughBorrowsInvalidateNumericProofs) {
			const std::string functions = "fn set(int& n) { n = 2; } fn put(int* p) { *p = 2; } fn<int*> address(int& n) = &n; ";
			const std::string start     = functions + "fn run(bool flag) { int n { .constraint = 0..3 } = 1; int other = 1; ";
			for (const char *write : { "set(n);", "def p := &n; put(p);", "int& r = n; r++;", "*address(n) = 2;", "def p = &other; if (flag) p = &n; *p = 2;",
			                           "void later := { set(n); }; later;" }) {
				SCOPED_TRACE(write);
				EXPECT_EQ(checkSource(start + write + " n++; }").constraintChecks.size(), 1u);
			}
			EXPECT_TRUE(checkSource(start + "def p := &n; set(other); n++; }").constraintChecks.empty());
			const std::string read = "fn read(final int& n) {} fn peek(const int* p) {} ";
			expectError(read + "fn run() { int n { .constraint = 0..3 } = 2; read(n); peek(&n); n++; }", Code::BindingConstraintViolation);
		}

		TEST (SemanticStorageReferences, ShowsBothExactOverloads) {
			for (const std::string reference : { "int&", "final int&" }) {
				SCOPED_TRACE(reference);
				const std::string functions = "fn f(int n) {} fn f(" + reference + " n) {} ";
				const char       *binding   = reference == "int&" ? "int n = 1;" : "int n := 1;";
				EXPECT_NO_THROW(checkSource(functions + "fn run() { f(3); }"));
				try {
					checkSource(functions + "fn run() { " + binding + " f(n); }");
					FAIL() << "Expected an ambiguous call";
				} catch (const cde::ClothDiagnostic &error) {
					EXPECT_EQ(error.getCode(), Code::AmbiguousCall);
					const auto &labels = error.getSourceLabels();
					ASSERT_EQ(labels.size(), 3u);
					EXPECT_NE(labels[1].text, labels[2].text);
					for (std::size_t i = 1; i < labels.size(); ++i) EXPECT_TRUE(labels[i].text == "f(int)" || labels[i].text == "f(" + reference + ")");
				}
			}
			expectError("fn f(int& x) {} fn f(final int& x) {}", Code::DuplicateFunction);
		}

		TEST (SemanticStorageReferences, ReadOnlyReferencesRequireExactEagerStorage) {
			const std::string read = "fn<int> read(final int& n) = n; ";
			EXPECT_NO_THROW(checkSource(read + "fn<int> relay(final int& n) { int& view := n; return read(view); } "
			                                   "fn<int> run(final int n, int v ?: read(n)) = v;"));
			for (const char *body :
			     { "read(1 + 2);", "int<12> n := 2; read(n);", "int n = { return 2; }; read(n);", "int? n = 2; if (n != null) read(n);", "int& r := 3;" }) {
				SCOPED_TRACE(body);
				expectError(read + "fn run() { " + body + " }", Code::InvalidStorageReference);
			}
			expectError(read + "fn run() { def f = read; }", Code::FunctionValue);
			expectError("fn f(int x, final int& v ?: x) {}", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, ReadOnlyAliasesCannotGrantWriteAccess) {
			const std::string prefix = "fn bump(int& x) { x++; } fn bad(final int& x) { int& view := x; ";
			for (const char *write : { "x = 1;", "view += 1;", "view++;", "x, view = 1, 2;" }) {
				SCOPED_TRACE(write);
				expectError(prefix + write + " }", Code::ImmutableBinding);
			}
			for (const char *borrow : { "int& alias = view;", "bump(x);", "bump(view);", "def p = &view; bump(*p);" }) {
				SCOPED_TRACE(borrow);
				expectError(prefix + borrow + " }", Code::InvalidStorageReference);
			}
			expectError("fn bad() { int n { .constraint = 0..3 } = 2; int& view := n; int& writer = view; }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, ReadOnlyPointerReferencesProtectTheSlot) {
			const std::string read = "fn<int> read(final int*& slot) = *slot; ";
			expectError(read + "fn run() { int n = 1; read(&n); }", Code::InvalidStorageReference);
			expectError("fn rebind(int*& slot) {}", Code::InvalidStorageReference);
			expectError("fn bad(final int*& slot, int* other) { slot = other; }", Code::ImmutableBinding);
			expectError("fn bad(final int*& slot) { int*& writer = slot; }", Code::InvalidStorageReference);
			expectError("fn bad(final int*& slot) { def p = &slot; *p = slot; }", Code::ImmutableBinding);
			expectError("fn bad(final int**& slot) { int local = 1; *slot = &local; }", Code::PointerLifetime);
			expectError("fn bad(final int**& slot, final int* other) { *slot = other; }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, ChecksLifetimeAtEveryPointerWrite) {
			const std::string prefix = "fn run(bool flag) { int outer = 0; def p = &outer; ";
			for (const char *body : { "p = &inner;", "def pp = &p; *pp = &inner;", "int*& r = p; r = &inner;", "def pp = &p; def ppp = &pp; **ppp = &inner;",
			                          "def innerPtr = &inner; def pp = &p; pp = &innerPtr;" })
				expectError(prefix + "if (flag) { int inner = 2; " + body + " } }", Code::PointerLifetime);
			expectError("fn<int> run() { int n = 1; return &n; }", Code::PointerLifetime);
			expectError("fn<int*> run() { int n = 1; return &n; }", Code::PointerLifetime);
			expectError(prefix + "def array = [p]; }", Code::PointerLifetime);
			EXPECT_NO_THROW(checkSource(prefix + "if (flag) { def pp = &p; *pp = &outer; } }"));
		}

		TEST (SemanticStorageReferences, DirectCallsRequireTheDeclaredPointerType) {
			const std::string clear = "fn clear(int* p) { *p = 0; } ";
			EXPECT_NO_THROW(checkSource(clear + "fn relay(final int* p) { clear(p); } fn run() { int n = 1; relay(&n); }"));
			expectError(clear + "fn run() { int n = 1; clear(n); }", Code::NoMatchingCall);
			expectError(clear + "fn run() { int<8> n = 1; clear(&n); }", Code::NoMatchingCall);
			expectError(clear + "fn run() { clear(null); }", Code::NoMatchingCall);
			expectError(clear + "fn run() { int n := 1; clear(&n); }", Code::NoMatchingCall);
			expectError(clear + "fn run() { def f = clear; }", Code::FunctionValue);
			expectError("fn<T> keep<T>(T x) = x; fn run() { int n = 1; def p = keep(&n); }", Code::NoMatchingCall);
			expectError("fn clear(final int* p) { int n = 0; p = &n; }", Code::ImmutableBinding);
			expectError("typedef<class> Box { pub mt clear(int* p) { *p = 0; } }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, BorrowedCallerSlotsKeepTheirOwnLifetimes) {
			EXPECT_NO_THROW(checkSource("fn store(int** slot) { *slot = &**slot; **slot = 7; } "
			                            "fn relay(int** slot) { store(slot); } fn run(int* p) { relay(&p); int local = 1; p = &local; }"));
			EXPECT_NO_THROW(checkSource("fn<int*> same(int* p) = p;"));
			expectError("fn<T> stop<T>(int* p) { while (true) {} } fn run(int* p) { int* q = stop(p); }", Code::PointerLifetime);
			expectError("fn leak(int* p) { def values = [p]; }", Code::PointerLifetime);
			expectError("fn save(int** dst) { int n = 1; *dst = &n; }", Code::PointerLifetime);
			expectError("fn save(int** dst, final int* src) { *dst = src; }", Code::PointerLifetime);
			expectError("fn save(int** dst, int& other) { *dst = &other; }", Code::PointerLifetime);
			expectError("fn save(int** dst, int** src) { int*& r = *dst; r = *src; }", Code::PointerLifetime);
			expectError("fn save(int*** dst, int** src) { *dst = src; }", Code::PointerLifetime);
			expectError("fn save(int* p, bool condition) { if (condition) { int inner = 1; p = &inner; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, PointerResultsFollowOneCallerBorrow) {
			const std::string same = "fn<int*> same(int* p) = p; ";
			EXPECT_NO_THROW(checkSource(same + "fn<int*> relay(int* p) { def saved = p; int n = 0; p = &n; return same(saved); }"));
			EXPECT_NO_THROW(checkSource(same + "fn discard(int* p) { same(p); }"));
			EXPECT_NO_THROW(checkSource("fn<const int*> view(final int& n) = &n; fn<int*> inner(int** pp) = *pp; "
			                            "fn<int**> chain(int** pp) = &*pp; fn<int*> relay(int** pp) = inner(chain(pp));"));
			for (const char *body :
			     { "int n = 0; p = &n; return p;", "int n = 0; def pp := &p; *pp = &n; return p;", "int n = 0; int*& r = p; r = &n; return p;",
			       "int n = 0; if (b) p = &n; return p;", "int n = 0; void later = { p = &n; }; later; return p;", "int n = 0; while (b) { p = &n; } return p;",
			       "int n = 0; return same(&n);", "if (b) return p; return q;" }) {
				SCOPED_TRACE(body);
				expectError(same + "fn<int*> bad(int* p, int* q, bool b) { " + body + " }", Code::PointerLifetime);
			}
			expectError("fn<int**> bad(int* p) = &p;", Code::PointerLifetime);
			expectError(same + "fn bad(int* outer, bool b) { if (b) { int inner = 0; outer = same(&inner); } }", Code::PointerLifetime);
			expectError("fn<int*> bad(int[] a) = &a[0];", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, ReturnsWritableScalarStorageFromOneParameter) {
			const std::string slot = "fn<int&> slot(int& n) = n; ";
			const auto  program    = checkSource(slot + "fn<int&> relay(bool b, int& n) = if (b) slot(n) else { int& alias = n; alias; }; "
			                                            "fn<int*> address(int& n) = &relay(false, n); fn set(int& n) { n = 2; } "
			                                            "fn<int> run(int& n) { int& alias = slot(n); def saved = slot(n); set(slot(alias)); return saved; }");
			const auto &relay      = program.declarations.at(&program.units.front()->getGlobals().at("relay").front());
			ASSERT_TRUE(relay.returns.front().reference());
			EXPECT_EQ(relay.borrowResultSource, 1u);
			EXPECT_NO_THROW(checkSource("fn<int&> cell(int** pp) = **pp; fn<int&> outer(int* p, int* q ?: p) = *q; "
			                            "fn<int&> saved(int* p) { int& n = outer(p); int local = 0; p = &local; return n; }"));
			EXPECT_NO_THROW(checkSource("using std::system; fn<int?&> whole(int?& x) { if (x != null) return x; return x; } "
			                            "fn<int&> early(int& n, bool b) = if (b) { return n; } else if (b) std::exit(1) else n;",
			                            {}, STANDARD_LIBRARY));
			expectError("fn<int?&> whole(int?& x) = x; fn<int> bad() { int? x = 1; int?& alias = whole(x); alias = null; return x + 1; }",
			            Code::NullablePayloadAccess);
			expectError(slot + "fn bad(int*?& dst) { int n = 0; dst = &slot(n); }", Code::PointerLifetime);
			expectError(slot + "fn<int&> bad(int n) = slot(n);", Code::PointerLifetime);
			expectError(slot + "fn<int&> bad(int& n) { def saved = slot(n); return saved; }", Code::PointerLifetime);
			expectError(slot + "fn bad(int& n, bool b) { int& alias = if (b) slot(n) else slot(n); }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, RejectsReferenceResultsWithoutAStableWritableSource) {
			for (const char *source :
			     { "fn<int&> bad() { int local = 0; return local; }", "fn<int&> bad(int n) = n;",
			       "fn<int&> bad(int& n, bool b) = if (b) { int local = 0; local; } else n;", "fn<int&> bad(int* p) { int local = 0; p = &local; return *p; }",
			       "fn<int&> bad(int& a, int& b, bool pick) { if (pick) return a; return b; }", "fn<int&> bad(int& a, int& b, bool pick) = if (pick) a else b;",
			       "fn<int&> bad(int& n) = bad(n);", "fn<int&> bad(int[] items) = items[0];", "fn<int&> bad<T>(int& n) = n;",
			       "fn<int&, int> bad(int& n) = n, 1;", "fn<int*&> bad(final int*& p) = p;" }) {
				SCOPED_TRACE(source);
				expectError(source, Code::PointerLifetime);
			}
			for (const char *source :
			     { "fn<int&> bad(int& n) = n + 0;", "fn<int&> bad() = 3;", "fn<int&> bad(final int& n) = n;", "fn<int&> bad(const int* p) = *p;",
			       "fn<int&> bad(int& n) { int& view := n; return view; }", "fn<int&> bad(int<12>& n) = n;",
			       "fn<int&> bad(int?& n) { if (n != null) return n; while (true) {} }", "fn<int&> bad(int& n, bool pick) = if (pick) n else n + 1;" }) {
				SCOPED_TRACE(source);
				expectError(source, Code::InvalidStorageReference);
			}
			expectError("fn<int&> stop() { while (true) {} } fn bad() { def indirect = stop; }", Code::FunctionValue);
		}

		TEST (SemanticStorageReferences, CallWritesRequireAWritableReferenceResult) {
			const std::string functions = "fn<int> copy(int n) = n; fn<int*> address(int& n) = &n; fn<int&> slot(int& n) = n; ";
			for (const std::string target : { "copy(n)", "address(n)" }) {
				for (const char *op : { " = 2;", " += 1;", "++;", "--;" }) {
					SCOPED_TRACE(target + op);
					expectError(functions + "fn bad(int n) { " + target + op + " }", Code::InvalidStorageReference);
				}
			}
			expectError(functions + "fn bad(final int n) { slot(n) = 2; }", Code::InvalidStorageReference);
			expectError("using std::system; " + functions + "fn bad() { copy(std::exit(7)) = 1; }", Code::InvalidStorageReference, STANDARD_LIBRARY);
			expectError(functions + "fn bad(int n) { slot(n) = \"wrong\"; }", Code::TypeMismatch);
			expectError("fn<bool&> flag(bool& b) = b; fn bad(bool b) { flag(b)++; }", Code::UnaryOperand);
		}

		TEST (SemanticStorageReferences, CallWritesTrackTheCapturedNullableSlot) {
			const std::string functions = "fn<int?&> whole(int?& n) = n; fn<int?&> cell(int?* p) = *p; ";
			EXPECT_NO_THROW(checkSource(functions + "fn<int> run(int? n) { whole(n) = 1; return n + 1; }"));
			expectError(functions + "fn<int> bad(int? n) { whole(n) = if (true) { n = 1; null; } else null; return n + 1; }", Code::NullablePayloadAccess);
			const std::string redirect = functions + "fn<int> run() { int? a = null; int? b = null; def p = &a; "
			                                         "cell(p) = if (true) { p = &b; 1; } else 0; ";
			EXPECT_NO_THROW(checkSource(redirect + "return a + 1; }"));
			expectError(redirect + "return *p + 1; }", Code::NullablePayloadAccess);
			expectError(functions + "fn<int> bad(int?* p, int?* q) { cell(p) = if (true) { p = q; 1; } else 0; return *p + 1; }", Code::NullablePayloadAccess);
			expectError(functions + "fn<int> bad(bool pick) { int? a = null; int? b = null; def p = &a; if (pick) p = &b; "
			                        "cell(p) = if (true) { a = 1; null; } else null; return a + 1; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, CallWritesCheckTheOriginalFieldOwnerAfterTheRightOperand) {
			const std::string functions = "typedef<class> Box(pub def<int> n); fn<int&> pick(int& left, int& right) = right; "
			                              "fn<int&> cell(int* p, int* q ?: p) = *q; fn test(Box a, Box b) { ";
			for (const char *target : { "pick(right = a.n, left = b.n)", "cell(&a.n)", "pick(b.n, cell(&a.n))" }) {
				SCOPED_TRACE(target);
				expectError(functions + target + " += if (true) { a::delete; 1; } else 0; }", Code::DeletedClassAccess);
				EXPECT_NO_THROW(checkSource(functions + target + " = if (true) { a = b; a::delete; 1; } else 0; }"));
			}
		}

		TEST (SemanticStorageReferences, MapsReturnedPointerLayersAndOmittedArguments) {
			const std::string forward = "fn<int*> last(int* p, int* q ?: p, int* r ?: q) = r; ";
			EXPECT_NO_THROW(checkSource(forward + "fn<int*> use(int* p) = last(p);"));
			expectError(forward + "fn<int*> bad(int* p) { int n = 0; return last(p, q = &n); }", Code::PointerLifetime);
			const std::string pick = "fn<int*> take(int* p, int n) = p; ";
			EXPECT_NO_THROW(checkSource(pick + "fn<int*> saved(int* p) { int n = 0; return take(p = p, n = if (true) { p = &n; 0; } else 0); }"));
			expectError(pick + "fn<int*> bad(int* p) { int n = 0; def saved := p; p = &n; "
			                   "return take(p = p, n = if (true) { p = saved; 0; } else 0); }",
			            Code::PointerLifetime);
			EXPECT_NO_THROW(checkSource("fn<int*?> empty() = null; fn<int*?> maybe(int* p, bool b) = if (b) p else empty(); "
			                            "fn<int*?> copy(int*? p, bool b) { if (b) p = null; return p; }"));
			expectError("fn<const int*> view(int* p) = p; fn bad(int* p) { *view(p) = 1; }", Code::ImmutableBinding);
			expectError("fn<int**> chain(int** pp) = pp; fn bad(int** pp) { int n = 0; *chain(pp) = &n; }", Code::PointerLifetime);
			expectError("fn<int*> first(int** pp) = *pp; fn<int*> bad(int* p) { int n = 0; p = &n; return first(&p); }", Code::PointerLifetime);
			expectError("fn<int*> bad(bool b, int* p) = if (b) { int local = 0; &local; } else p;", Code::PointerLifetime);
			expectError("fn<int*> a(int* p) = b(p); fn<int*> b(int* p) = a(p);", Code::PointerLifetime);
			expectError("fn<int*?> empty() = null; fn bad() { def f = empty; }", Code::FunctionValue);
		}

		TEST (SemanticStorageReferences, AReturnedBorrowInvalidatesAliasedSlots) {
			const std::string helpers = "fn<int?*> addr(int?& n) = &n; fn<int*?*> slot(int*?& p) = &p; ";
			expectError(helpers + "fn<int> bad(bool b) { int? x = 1; int? y = 2; def p = addr(x); if (b) { p = addr(y); } "
			                      "int?& cell = *p; cell = null; return x + 1; }",
			            Code::NullablePayloadAccess);
			expectError(helpers + "fn<int*?> bad(int*? p, bool b) { int local = 0; int*? q = null; def dst = slot(p); "
			                      "if (b) { dst = slot(q); } int*?& ref = *dst; ref = &local; return p; }",
			            Code::PointerLifetime);
			expectError("fn take(int*?& p) { p = null; } fn<int*?> bad(int*? p, bool b) { int n = 0; p = &n; "
			            "if (b) { take(p); } return p; }",
			            Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, DefaultsCanReadBorrowedPointers) {
			EXPECT_NO_THROW(checkSource("fn<int> read(int* p, int* q ?: p, int n ?: *q) = n;"));
			expectError("fn clear(int* p) { *p = 0; } fn bad(int* p, int n ?: if (true) { clear(p); 1; } else 0) {}", Code::InvalidParameterDefault);
			expectError("fn bad(int* p, int n ?: if (true) { def q = p; *q = 0; 1; } else 0) {}", Code::InvalidParameterDefault);
			expectError("fn bad(int value, int* p ?: &value) {}", Code::TypeMismatch);
			expectError("fn bump(int& n) { n++; } fn bad(int* p, int n ?: if (true) { bump(*p); 1; } else 0) {}", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, DereferenceRequiresPresenceAtThePointOfUse) {
			EXPECT_NO_THROW(checkSource("fn<int> read(int*? p) { if (null == p) return 0; return *p; } "
			                            "fn update(int*? p) { if (p != null && *p == 1) { def copy := p; p = null; *copy = 2; } }"));
			for (const char *body : { "return *p;", "if (p != null) { p = null; return *p; } return 0;", "if (p != null) { p = other; *p = 0; } return 0;",
			                          "void clear = { p = null; }; if (p != null) { clear; return *p; } return 0;" }) {
				SCOPED_TRACE(body);
				expectError(std::string("fn<int> bad(int*? p, int*? other) { ") + body + " }", Code::NullablePayloadAccess);
			}
			expectError("fn bad(int*? p) { def copy = p; }", Code::ExplicitNullableType);
			expectError("fn bad(final int*? p) { p = null; }", Code::ImmutableBinding);
			EXPECT_NO_THROW(checkSource("fn clear(int*? p) { if (p != null) { int*?* pp = &p; *pp = null; } }"));
			expectError("fn bad(int*? p) { if (p != null) { int*& view := p; } }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, NullableBorrowsUseTheDeclaredSlot) {
			EXPECT_NO_THROW(checkSource("fn<int> look(final int?& x) { if (x == null) return 0; return x; } "
			                            "fn<int> read(int?* p) { if (*p != null) return *p; return 0; } "
			                            "fn<int> run() { int? x = 2; int?& alias = x; int?& view := alias; def p = &x; "
			                            "alias = null; *p = 41; alias++; return x + look(view) + read(&alias); }"));
			expectError("fn read(final int& x) {} fn bad(int? x) { if (x != null) read(x); }", Code::InvalidStorageReference);
			expectError("fn read(int* p) {} fn bad(int? x) { if (x != null) read(&x); }", Code::NoMatchingCall);
			expectError("fn read(int?* p) {} fn bad(int x) { read(&x); }", Code::NoMatchingCall);
			expectError("fn clear(int?& x) {} fn bad() { int? x := 1; clear(x); }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, AliasedWritesInvalidatePresence) {
			const std::string functions = "fn clear(int?& x) { x = null; } fn erase(final int?* p) { *p = null; } ";
			for (const char *write : { "clear(x);", "erase(p);", "clear(*p);", "*p = null;", "alias = null;", "clear(alias);",
			                           "int?& second = *p; second = null;", "void later = { clear(alias); }; later;" }) {
				SCOPED_TRACE(write);
				expectError(functions + "fn<int> bad(int? x) { int?& alias = x; def p = &x; if (x != null) { " + write + " return x + 1; } return 0; }",
				            Code::NullablePayloadAccess);
			}
			EXPECT_NO_THROW(checkSource(functions + "fn inspect(final int?& x) {} fn<int> run(int? x) { "
			                                        "if (x != null) { int? y = 2; def p = &y; erase(p); inspect(x); int copy = x; "
			                                        "clear(x); if (x != null) return x + copy; } return 0; }"));
			expectError(functions + "fn<int> bad(final int?& x, int?& y) { if (x != null) { clear(y); return x + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError("fn<int> bad(int?* p, final int?* q) { if (*p != null) { *q = null; return *p + 1; } return 0; }", Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, PointerRedirectionAndJoinsRespectAliasIdentity) {
			const std::string locals = "fn<int> run(bool b) { int? x = 1; int? y = 2; def p = &x; ";
			EXPECT_NO_THROW(checkSource(locals + "int?& alias = *p; p = &y; alias = null; return *p + y; }"));
			EXPECT_NO_THROW(checkSource(locals + "if (b) p = &y; int? separate = 42; *p = null; return separate; }"));
			expectError(locals + "if (b) p = &y; *p = null; return x + 1; }", Code::NullablePayloadAccess);
			expectError(locals + "void later = { *p = null; }; p = &y; later; return y + 1; }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(locals + "def fixed := &y; void later = { *fixed = null; }; later; return x + 1; }"));
			expectError(locals + "if (b) p = &y; def q = &x; if (true) { int?& alias = *p; q = &alias; } def copy = q; *copy = null; return x + 1; }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(locals + "if (b) { int? x = 3; *p = null; return x; } return 0; }"));
			expectError(locals + "while (b) { int n = x + 1; *p = null; } return 0; }", Code::NullablePayloadAccess);
			expectError("fn clear(int?& n) { n = null; } " + locals + "while (b) { int n = x + 1; clear(x); } return 0; }", Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource("fn clear(int?& n) { n = null; } " + locals + "while (x != null) { int n = x + 1; clear(x); } return 0; }"));
		}

		TEST (SemanticStorageReferences, WrittenArgumentsCaptureAddressesBeforeTheCall) {
			const std::string functions = "fn erase(int?* p, int n) { *p = null; } fn chain(int?** pp, int n) { **pp = null; } "
			                              "fn view(final int?*& p, int n) { *p = null; } ";
			const std::string locals    = functions + "fn<int> run() { int? x = 1; int? y = 2; def p = &x; ";
			const std::string redirect  = "n = if (true) { p = &y; 0; } else 0); ";
			EXPECT_NO_THROW(checkSource(locals + "erase(p = p, " + redirect + "return y + 1; }"));
			expectError(locals + "erase(p = p, " + redirect + "return x + 1; }", Code::NullablePayloadAccess);
			for (const char *call : { "chain(pp = &p, ", "view(p = p, " }) {
				SCOPED_TRACE(call);
				EXPECT_NO_THROW(checkSource(locals + call + redirect + "return x + 1; }"));
				expectError(locals + call + redirect + "return y + 1; }", Code::NullablePayloadAccess);
			}
			expectError("fn<int> bad(int?* p, int?* other) { *p = if (true) { p = other; 1; } else 0; return *p + 1; }", Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, NullablePointerSlotsRetainTheCallersLifetime) {
			const std::string clear = "fn clear(int*?& p) { p = null; } ";
			expectError(clear + "fn<int> bad(int*? p) { if (p != null) { clear(p); return *p; } return 0; }", Code::NullablePayloadAccess);
			expectError("fn bad(int*?& p) { int local = 1; p = &local; }", Code::PointerLifetime);
			expectError("fn bad(int*?& p, final int* other) { p = other; }", Code::PointerLifetime);
			expectError("fn bad(int*?* pp) { int local = 1; *pp = &local; }", Code::PointerLifetime);
			EXPECT_NO_THROW(checkSource("fn retain(int*?& p) { if (p != null) p = &*p; } "
			                            "fn<int> run(int*?* pp) { if (*pp != null) { **pp = 42; return **pp; } return 0; }"));
		}

		TEST (SemanticStorageReferences, NullableParametersAcceptOnlyMatchingBorrowsOrNull) {
			const std::string read = "fn<int> read(int*? p) { if (p != null) return *p; return 0; } ";
			EXPECT_NO_THROW(checkSource(read + "fn<int> relay(int*? p, int*? q ?: p) = read(q); "
			                                   "fn<int> run() { int n = 42; return relay(&n) + relay(null); }"));
			expectError(read + "fn bad() { int<8> n = 1; read(&n); }", Code::NoMatchingCall);
			expectError(read + "fn bad() { def callback = read; }", Code::FunctionValue);
			expectError(read + "fn bad(int*? p, int n ?: read(p)) {}", Code::InvalidParameterDefault);
			expectError("fn need(int* p) {} fn bad(int*? p) { need(p); }", Code::NoMatchingCall);
			expectError("fn<T> keep<T>(T x) = x; fn bad(int*? p) { int*? copy = keep(p); }", Code::NoMatchingCall);
			expectError("fn bad(int*? p) { int*? saved = { return p; }; }", Code::PointerLifetime);
			expectError("fn bad(int*? p) { def items = [p]; }", Code::PointerLifetime);
			EXPECT_NO_THROW(checkSource("fn<int*?> same(int*? p) = p;"));
			expectError("fn<T> stop<T>() { while (true) {} } fn bad() { int*? p = stop(); }", Code::PointerLifetime);
			expectError("typedef<class> Box { pub mt read(int*? p) {} }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, NullablePointersPreserveEachTargetLifetime) {
			EXPECT_NO_THROW(checkSource("fn set(int**? pp) { if (pp != null) { *pp = &**pp; **pp = 42; } } "
			                            "fn run() { int n = 0; int* p = &n; int**? pp = null; pp = &p; set(pp); pp = null; }"));
			expectError("fn bad(bool b) { int*? p = null; if (b) { int n = 1; p = &n; } }", Code::PointerLifetime);
			expectError("fn bad(bool b) { int n = 1; int**? pp = null; if (b) { int* p = &n; pp = &p; } }", Code::PointerLifetime);
			expectError("fn bad(int**? pp) { if (pp != null) { int n = 1; *pp = &n; } }", Code::PointerLifetime);
			expectError("fn bad(int**? pp, final int* other) { if (pp != null) { *pp = other; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, ReadOnlyPointersCanObserveEagerStorage) {
			const std::string read = "fn<int> read(const int* p) = *p; ";
			EXPECT_NO_THROW(checkSource(read + "fn<int> run(final int n) { int frozen := 4; int bounded { .constraint = 0..6 } = 3; "
			                                   "int& view := bounded; const int* p = &n; p = &frozen; return *p + read(&bounded) + read(&view); }"));
			for (const char *body : { "*p = 1;", "*p += 1;", "*p++;", "def copy = &*p; *copy = 1;" }) {
				SCOPED_TRACE(body);
				expectError(std::string("fn bad(const int* p) { ") + body + " }", Code::ImmutableBinding);
			}
			expectError("fn bad(const int* p) { int& writer = *p; }", Code::InvalidStorageReference);
			expectError("fn write(int* p) {} fn bad(const int* p) { write(p); }", Code::NoMatchingCall);
			expectError("fn bad(const int* p) { int* q = p; }", Code::TypeMismatch);
			expectError("fn bad(final const int* p, const int* other) { p = other; }", Code::ImmutableBinding);
			expectError(read + "fn bad() { read(&42); }", Code::InvalidStorageReference);
			expectError(read + "fn bad() { int x = { return 42; }; read(&x); }", Code::InvalidStorageReference);
		}

		TEST (SemanticStorageReferences, PointerQualificationIsLocalToEachLayer) {
			EXPECT_NO_THROW(checkSource("fn put(int* const* pp) { **pp = 42; } fn<int> read(const int* const* pp) = **pp; "
			                            "fn<int> run(int x) { int* p = &x; put(&p); const int* view = p; return read(&view); }"));
			for (const char *body : { "*pp = &x;", "def copy = &*pp; *copy = &x;" }) {
				SCOPED_TRACE(body);
				expectError(std::string("fn bad(int* const* pp, int x) { ") + body + " }", Code::ImmutableBinding);
			}
			expectError("fn bad(int* const* pp) { int*& slot = *pp; }", Code::InvalidStorageReference);
			expectError("fn bad(const int** pp) { **pp = 1; }", Code::ImmutableBinding);
			// A writable inner slot cannot acquire a pointer to immutable storage through a second spelling.
			expectError("fn replace(const int** pp) {} fn bad(int** pp) { replace(pp); }", Code::NoMatchingCall);
			expectError("fn bad(int* p) { const int*& slot = p; }", Code::InvalidStorageReference);
			expectError("fn bad(const int*?* slot) { int local := 1; *slot = &local; }", Code::PointerLifetime);
			expectError("fn bad(const int*?& slot) { int local := 1; slot = &local; }", Code::PointerLifetime);
			expectError("fn<const int*> leak(final int x) = &x;", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, ReadOnlyCallsPreserveOnlyProtectedSlots) {
			EXPECT_NO_THROW(checkSource("fn inspect(const int?* p) {} fn<int> run(int? x) { "
			                            "if (x != null) { inspect(&x); return x + 1; } return 0; }"));
			EXPECT_NO_THROW(checkSource("fn inspect(int?*? const* slot) {} fn<int> run(int?*? p) { "
			                            "if (p != null) { inspect(&p); if (*p != null) return *p; } return 0; }"));
			expectError("fn clear(int?* const* pp) { **pp = null; } fn<int> bad(int? x) { def p = &x; "
			            "if (x != null) { clear(&p); return x + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError("fn forget(const int*?* slot) { *slot = null; } fn<int> bad(const int*? p) { "
			            "if (p != null) { forget(&p); return *p; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError("fn bad(const int?* p) { if (*p != null) *p = null; }", Code::ImmutableBinding);
		}

		TEST (SemanticStorageReferences, PointerDefaultsBorrowCallerStorage) {
			const std::string read = "fn<int> read(const int* p) = *p; ";
			EXPECT_NO_THROW(checkSource(read + "fn<int> earlier(int n, int v ?: read(&n)) = v; "
			                                   "fn<int> copy(int* p, const int* q ?: p) = *q; "
			                                   "fn<int> borrow(final int& n, const int* q ?: &n) = *q;"));
			expectError("fn bad(int n, const int* p ?: &n) {}", Code::PointerLifetime);
			expectError("fn bad(int* p, int* const* pp ?: &p) {}", Code::PointerLifetime);
			expectError("fn<int> edit(int* const* pp) { **pp = 2; return 0; } fn bad(int* const* pp, int n ?: edit(pp)) {}", Code::InvalidParameterDefault);
		}

		TEST (SemanticStorageReferences, QualifiersSurviveResolutionAndSpelling) {
			const auto  program    = checkSource("fn f(const int?* a, const int*? b, int* const* c, final const unsigned int<8>*? const**?& d) {}");
			const auto &parameters = program.declarations.at(&program.units.front()->getGlobals().at("f").front()).parameters;
			ASSERT_EQ(parameters.size(), 4u);
			EXPECT_EQ(parameters[0].spelling(), "const int?*");
			EXPECT_EQ(parameters[1].spelling(), "const int*?");
			EXPECT_EQ(parameters[2].spelling(), "int* const*");
			EXPECT_EQ(parameters[3].spelling(), "const unsigned int<8>*? const**?&");
			expectError("fn same(const int* p) {} fn same(final const int* p) {}", Code::DuplicateFunction);
		}

		TEST (SemanticStorageReferences, BorrowsTheClassHandleSlot) {
			const std::string boxes = "typedef<class> Box { pub def<int> value = 0; pub Box(int n) : () {} } typedef<class> Child : Box(0) {} "
			                          "fn replace(Box& slot, Box other) { slot = other; } ";
			EXPECT_NO_THROW(checkSource(boxes + "fn<int> run(Box first, Box next) { Box old := first; first::delete; replace(first, next); "
			                                    "Box& alias = first; const Box* fixed = &alias; (*fixed).value = 42; return first.value; }"));
			expectError(boxes + "fn bad(final Box box, Box other) { replace(box, other); }", Code::InvalidStorageReference);
			expectError(boxes + "fn bad(Child child, Box other) { replace(child, other); }", Code::InvalidStorageReference);
			expectError(boxes + "fn bad(const Box* slot, Box other) { *slot = other; }", Code::ImmutableBinding);
			expectError(boxes + "fn reset(Box?& slot) { slot = null; } fn<int> bad(Box? box) { "
			                    "if (box != null) { reset(box); return box.value; } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, BorrowsOnlyStoredFields) {
			const std::string cells = "typedef<struct> Cell { pub int value; } typedef<class> Box(pub def<Cell> cell) { "
			                          "pub operator [](int i) -> Cell { return cell; } } fn change(int& n) { n++; } fn<Cell> copy(Cell c) = c; ";
			EXPECT_NO_THROW(checkSource(cells + "fn<int> run(Box box, Cell cell) { change(box.cell.value); change(cell.value); "
			                                    "Cell fixed := cell; const int* p = &fixed.value; return *p; }"));
			expectError(cells + "fn bad(final Cell cell) { change(cell.value); }", Code::InvalidStorageReference);
			expectError(cells + "fn bad(Cell cell) { def p = &copy(cell).value; }", Code::InvalidStorageReference);
			expectError(cells + "fn bad(Box box) { change(box[0].value); }", Code::InvalidStorageReference);
			expectError(cells + "fn bad(Box box) { def p = &box[0]; }", Code::InvalidStorageReference);
			expectError(cells + "fn bad(int*?& saved, Box box) { saved = &box.cell.value; }", Code::PointerLifetime);
			expectError(cells + "fn bad(Box box) { box::delete; def p = &box.cell.value; }", Code::DeletedClassAccess);
		}

		TEST (SemanticStorageReferences, ChecksTheCapturedFieldOwnerAtUse) {
			const std::string prelude = "typedef<class> Box(pub def<int> n); fn set(int& n, int value) { n = value; } ";
			for (const char *use : { "def p = &a.n; a::delete; return *p;", "int& n = a.n; a::delete; n = 0; return 0;",
			                         "Box old := a; def p = &a.n; a = b; old::delete; return *p;", "set(a.n, if (true) { a::delete; 42; } else 0); return 0;",
			                         "def p = &a.n; *p = if (true) { a::delete; 1; } else 0; return 0;" }) {
				SCOPED_TRACE(use);
				expectError(prelude + "fn<int> bad(Box a, Box b) { " + use + " }", Code::DeletedClassAccess);
			}
			EXPECT_NO_THROW(checkSource(prelude + "fn<int> good(Box a, Box b) { def p = &a.n; p = &b.n; a::delete; return *p; }"));
			EXPECT_NO_THROW(checkSource(prelude + "fn<int> good(Box a) { int& n = a.n; int copy := n; a::delete; return copy; }"));
		}

		TEST (SemanticStorageReferences, FieldBorrowsInvalidatePresenceOnAliasedWrites) {
			const std::string fields = "typedef<struct> Cell { pub int? n; } typedef<class> Box(pub def<int?> n); ";
			EXPECT_NO_THROW(checkSource(fields + "fn look(final int?& n) {} fn<int> read(Box box) { int?& r := box.n; "
			                                     "if (r != null) { look(r); return r; } return 0; }"));
			EXPECT_NO_THROW(checkSource(fields + "fn look(const int?* n) {} fn<int> read(Box box) { "
			                                     "if (box.n != null) { look(&box.n); return box.n; } return 0; }"));
			expectError(fields + "fn<int> bad(Box box) { def p = &box.n; if (box.n != null) { *p = null; return box.n + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(fields + "fn<int> bad(Box box) { int?& r = box.n; if (r != null) { box.n = null; return r + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(fields + "fn<int> bad(Cell cell) { def p = &cell.n; if (*p != null) { cell = {null}; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(fields + "fn clear(Box box) { box.n = null; } fn<int> bad(Box box) { def p = &box.n; "
			                     "if (*p != null) { clear(box); return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, BorrowsStoredGrowableArrayElements) {
			const std::string prelude = "typedef<struct> Row { pub int n; } fn bump(int& n) { n++; } fn read(final int& n) {} ";
			EXPECT_NO_THROW(checkSource(prelude + "fn run(int[] a, final int[] b, Row[] rows) { int& n = a[0]; bump(n); read(b[0]); bump(rows[0].n); }"));
			EXPECT_NO_THROW(checkSource(prelude + "fn run(int[]? a) { if (a != null) bump(a[0]); }"));
			expectError(prelude + "fn bad(final int[] a) { bump(a[0]); }", Code::InvalidStorageReference);
			expectError(prelude + "fn bad(final Row[] rows) { bump(rows[0].n); }", Code::InvalidStorageReference);
			expectError(prelude + "fn<int[]> copy(int[] a) = a; fn bad(int[] a) { read(copy(a)[0]); }", Code::InvalidStorageReference);
			expectError(prelude + "typedef<class> Rows(pub def<int[]> data) { pub operator [](int i) -> int[] = data; } "
			                      "fn bad(Rows rows) { read(rows[0][0]); }",
			            Code::InvalidStorageReference);
			expectError(prelude + "fn bad() { def p = &[1, 2][0]; }", Code::InvalidStorageReference);
			expectError(prelude + "fn bad(int*?& saved, int[] a) { saved = &a[0]; }", Code::PointerLifetime);
			expectError("typedef<class> Bucket(pub def<int[]> a); fn<int> bad(Bucket b) { def p = &b.a[0]; b::delete; return *p; }", Code::DeletedClassAccess);
			expectError(prelude + "fn bad(int[] a) { int*? saved = null; if (true) { saved = &a[0]; } }", Code::PointerLifetime);
			expectError(prelude + "fn<int> bad(int?[] a) { int?& n = a[0]; if (n != null) { a[0] = null; return n + 1; } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, TracksNullableBorrowsOfGrowableCells) {
			const std::string start = "fn clear(int?& n) { n = null; } fn<int> run(int?[] a, int i, bool again) { "
			                          "int?[] copy = a; int?& first = a[0]; def p := &a[0]; int?& other = a[1]; def q := &a[1]; ";
			for (const char *read : { "a[0]", "first", "*p" }) {
				SCOPED_TRACE(read);
				const std::string check = start + "if (" + read + " != null) { ";
				EXPECT_NO_THROW(checkSource(check +
				                            "clear(a[0 + 1]); clear(copy[i]); other = null; *q = null; a[1] = null; "
				                            "while (again) { clear(other); } return " +
				                            read + " + 1; } return 0; }"));
				for (const char *write : { "clear(a[0]);", "clear(a[i]);", "first = null;", "*p = null;", "a[i] = null;", "a = [null, 2];",
				                           "a.insert(0, null);", "a.removeAt(0);" }) {
					SCOPED_TRACE(write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
			}
		}

		TEST (SemanticStorageReferences, TracksNullableBorrowsThroughGrowableStructFields) {
			const std::string start = "typedef<struct> Row { pub int? value, pub int?[]? cells; } fn clear(int?& n) { n = null; } ";
			const std::string field = start + "fn<int> run(Row row, int i) { if (row.cells == null || row.cells[0] == null) return 0; ";
			EXPECT_NO_THROW(checkSource(field + "clear(row.cells[1]); return row.cells[0] + 1; }"));
			expectError(field + "clear(row.cells[i]); return row.cells[0] + 1; }", Code::NullablePayloadAccess);
			const std::string cell = start + "fn<int> run(Row[] rows, int i) { if (rows[0].value == null) return 0; ";
			EXPECT_NO_THROW(checkSource(cell + "clear(rows[1].value); return rows[0].value + 1; }"));
			expectError(cell + "clear(rows[i].value); return rows[0].value + 1; }", Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, KeepsPotentiallyAliasedGrowableBorrowsConservative) {
			expectError("typedef<struct> Pair { pub int? x, pub int? y; } fn clear(int?& n) { n = null; } "
			            "fn<int> run(Pair[] rows, bool flag) { def x := &rows[0].x; def y := &rows[0].y; def p := if (flag) x else y; "
			            "if (*p == null) return 0; clear(rows[0].x); return *p + 1; }",
			            Code::NullablePayloadAccess);
			expectError("typedef<struct> Row { pub int?[] cells; } fn<int> run(Row[] rows) { int?& n = rows[1].cells[0]; "
			            "rows.removeAt(0); if (rows[0].cells[0] == null) return 0; n = null; return rows[0].cells[0] + 1; }",
			            Code::NullablePayloadAccess);
			expectError("typedef<class> Box(pub def<int?[]> a); fn clear(int?& n) { n = null; } "
			            "fn<int> run(Box box) { Box alias := box; if (box.a[0] == null) return 0; clear(alias.a[0]); return box.a[0] + 1; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, BorrowsScalarCellsOfEagerFixedArrayLocals) {
			const std::string prelude = "fn bump(int& n) { n++; } fn<int> read(final int& n) = n; ";
			EXPECT_NO_THROW(checkSource(prelude + "fn<int> run(int[2] items, final int[2] frozen) { bump(items[1]); int& r := frozen[0]; "
			                                      "const int* p = &frozen[1]; return read(frozen[0]) + r + *p; }"));
			for (const char *body : { "int[2] a := [1, 2]; bump(a[0]);", "int[2] a := [1, 2]; int& r = a[0];", "int[2]? a = [1, 2]; if (a != null) read(a[0]);",
			                          "int[2] a = { return [1, 2]; }; read(a[0]);", "read([1, 2][0]);" }) {
				SCOPED_TRACE(body);
				expectError(prelude + "fn bad() { " + body + " }", Code::InvalidStorageReference);
			}
			const std::string fields = "typedef<class> Box(pub def<int[2]> a) { pub operator [](int i) -> int[2] = a; } ";
			for (const char *cell : { "box.a[0]", "box[0][0]", "copy()[0]" }) {
				SCOPED_TRACE(cell);
				expectError(prelude + fields + "fn<int[2]> copy() = [1, 2]; fn bad(Box box) { read(" + cell + "); }", Code::InvalidStorageReference);
			}
			expectError("fn bad() { int[1] a := [1]; def p = &a[0]; *p = 2; }", Code::ImmutableBinding);
		}

		TEST (SemanticStorageReferences, BorrowsScalarCellsAcrossFixedDimensions) {
			const std::string start = "fn bump(int& n) { n++; } fn read(final int& n) {} ";
			EXPECT_NO_THROW(checkSource(start + "fn run(int[2][3] grid, final int[2][3] frozen, int i, int j) { "
			                                    "int& cell = grid[i][j]; int* p = &grid[i][j]; bump(grid[i][j]); "
			                                    "int& view := frozen[i][j]; const int* q = &frozen[i][j]; read(frozen[i][j]); }"));
			EXPECT_NO_THROW(checkSource(start + "fn run(int[2][1][3] cube, int i) { bump(cube[i][0][1]); }"));
			for (const char *type : { "int[][3]", "int[2][]", "int[][]" }) {
				SCOPED_TRACE(type);
				expectError(start + "fn bad(" + type + " grid) { read(grid[0][0]); }", Code::InvalidStorageReference);
			}
			expectError(start + "fn bad(int[2][3]? grid) { if (grid != null) read(grid[0][0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(int[2]?[3] grid) { if (grid[0] != null) read(grid[0][0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(int[2][3] grid) { def p = &grid[0]; }", Code::InvalidStorageReference);
			expectError(start + "fn bad(final int[2][3] grid) { bump(grid[0][0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(final int[2][3] grid) { def p = &grid[0][0]; *p = 2; }", Code::ImmutableBinding);
			expectError(start + "fn bad() { int[1][1] grid = { return [[1]]; }; read(grid[0][0]); }", Code::InvalidStorageReference);
			expectError(start + "fn<int[1][1]> make() = [[1]]; fn bad() { read(make()[0][0]); }", Code::InvalidStorageReference);
			expectError("fn<int&> bad(int[1][1] grid) = grid[0][0];", Code::PointerLifetime);
			expectError("fn bad(bool flag) { int*? p = null; if (flag) { int[1][1] grid = [[1]]; p = &grid[0][0]; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, TracksNullableBorrowsAcrossFixedDimensions) {
			const std::string start = "fn clear(int?& n) { n = null; } fn<int> run(int?[2][3] grid, int i, int j, bool again) { int?[2][3] copy = grid; ";
			for (const char *read : { "cell", "*p", "grid[1][2]" }) {
				const std::string check = start + "int?& cell = grid[1][2]; def p := &grid[1][2]; if (" + read + " != null) { ";
				for (const char *write : { "grid = copy;", "grid[i] = [1, 2, null];", "grid[1][j] = null;", "clear(grid[i][j]);", "*p = null;" }) {
					SCOPED_TRACE(std::string(read) + " after " + write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
				EXPECT_NO_THROW(checkSource(check + "grid[0] = copy[1]; clear(grid[0][j]); clear(grid[i][1]); copy = grid; clear(copy[1][2]); return " + read +
				                            " + 1; } return 0; }"));
			}
			const std::string joined = start + "def p = if (again) &grid[0][2] else &grid[1][2]; if (*p != null) { ";
			EXPECT_NO_THROW(checkSource(joined + "clear(grid[i][1]); return *p + 1; } return 0; }"));
			expectError(joined + "grid[1] = copy[0]; return *p + 1; } return 0; }", Code::NullablePayloadAccess);
			expectError(start + "int?& cell = grid[i][j]; if (cell != null) { while (again) { int n = cell + 1; grid[0] = copy[0]; } } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, BorrowsInlineFieldsOfFixedArrayRows) {
			const std::string start = "typedef<struct> Row { pub int n; } fn read(final int& n) {} fn bump(int& n) { n++; } ";
			EXPECT_NO_THROW(checkSource(start + "fn run(Row[2] rows, final Row[2] frozen, int i) { bump(rows[i].n); int& r := frozen[i].n; "
			                                    "const int* p = &frozen[i].n; read(*p); }"));
			expectError(start + "fn bad(final Row[2] rows) { bump(rows[0].n); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(final Row[2] rows) { def p = &rows[0].n; *p = 1; }", Code::ImmutableBinding);
			expectError(start + "fn<Row[1]> copy() = [{1}]; fn bad() { read(copy()[0].n); }", Code::InvalidStorageReference);
			expectError(start + "typedef<class> Box(pub def<Row[1]> rows) { pub operator [](int i) -> Row[1] = rows; } "
			                    "fn bad(Box box) { read(box[0][0].n); }",
			            Code::InvalidStorageReference);
			expectError(start + "fn bad(Row[1][1] rows) { read(rows[0][0].n); }", Code::InvalidStorageReference);
			expectError(start + "fn bad() { Row[1] rows = { return [{1}]; }; read(rows[0].n); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(Row[1]? rows) { if (rows != null) read(rows[0].n); }", Code::InvalidStorageReference);
			expectError(start + "typedef<struct> Outer { pub Row? inner; } fn bad(Outer[1] rows) { if (rows[0].inner != null) read(rows[0].inner.n); }",
			            Code::InvalidStorageReference);
			expectError(start + "typedef<struct> Outer { pub int[] inner; } fn bad(Outer[1] rows) { read(rows[0].inner[0]); }", Code::InvalidStorageReference);
			expectError(start + "fn<int&> bad(Row[1] rows) = rows[0].n;", Code::PointerLifetime);
			expectError(start + "fn bad(bool pick) { int*? saved = null; if (pick) { Row[1] rows = [{1}]; saved = &rows[0].n; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, TracksNullableFieldsBorrowedFromFixedRows) {
			const std::string start = "typedef<struct> Cell { pub int? n; } typedef<struct> Row { pub Cell left, pub Cell right; } "
			                          "fn clear(int?& n) { n = null; } fn<int> run(Row[2] rows, int i, bool again) { Row[2] copy = rows; ";
			for (const char *read : { "r", "*p", "rows[0].left.n" }) {
				const std::string check = start + "int?& r = rows[0].left.n; def p := &rows[0].left.n; if (" + read + " != null) { ";
				for (const char *write :
				     { "rows = [{{null}, {1}}, {{2}, {3}}];", "rows[i] = {{null}, {1}};", "rows[0].left = {null};", "rows[i].left.n = null;",
				       "clear(rows[0].left.n);", "*p = null;", "void later := { rows[0].left = {null}; }; later;" }) {
					SCOPED_TRACE(std::string(read) + " after " + write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
				EXPECT_NO_THROW(checkSource(check +
				                            "rows[1].left.n = null; rows[i].right = {null}; clear(rows[0].right.n); "
				                            "clear(copy[0].left.n); copy = rows; return " +
				                            read + " + 1; } return 0; }"));
				expectError(check + "while (again) { int n = " + read + " + 1; rows[i] = {{null}, {1}}; } } return 0; }", Code::NullablePayloadAccess);
			}
			const std::string joined = start + "def p = if (again) &rows[0].left.n else &rows[1].left.n; if (*p != null) { ";
			EXPECT_NO_THROW(checkSource(joined + "clear(rows[i].right.n); return *p + 1; } return 0; }"));
			expectError(joined + "rows[1].left.n = null; return *p + 1; } return 0; }", Code::NullablePayloadAccess);
			expectError(start + "def p = if (again) &rows[0].left.n else &rows[0].right.n; if (*p != null) { "
			                    "rows[0].right.n = null; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, FixedCellsLiveAsLongAsTheirArray) {
			EXPECT_NO_THROW(checkSource("fn<int> run(bool pick, int[2] a) { int* p = &a[0]; if (pick) p = &a[1]; return *p; }"));
			expectError("fn bad(bool flag) { int*? p = null; if (flag) { int[1] a = [1]; p = &a[0]; } }", Code::PointerLifetime);
			expectError("fn<int*> bad(int[1] copy) = &copy[0];", Code::PointerLifetime);
			expectError("fn<int&> bad() { int[1] a = [1]; return a[0]; }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, BorrowsScalarCellsOfFixedArrayFieldsInLocalStructs) {
			const std::string start = "typedef<struct> Row { pub int[2] cells; } typedef<struct> Pair { pub Row left, pub Row right; } "
			                          "fn bump(int& n) { n++; } fn read(final int& n) {} ";
			EXPECT_NO_THROW(checkSource(start + "fn run(Pair pair, final Row frozen, int i) { int& cell = pair.left.cells[i]; "
			                                    "bump(pair.right.cells[i]); int& view := frozen.cells[i]; const int* p = &frozen.cells[i]; read(*p); }"));
			expectError(start + "fn bad(final Row row) { bump(row.cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(final Row row) { def p = &row.cells[0]; *p = 1; }", Code::ImmutableBinding);
			expectError(start + "fn<Row> make() = {[1, 2]}; fn bad() { read(make().cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "typedef<class> Box(pub def<Row> row) { pub operator [](int i) -> Row = row; } "
			                    "fn bad(Box box) { read(box[0].cells[0]); }",
			            Code::InvalidStorageReference);
			expectError(start + "typedef<class> Box(pub def<Row> row); fn bad(Box box) { read(box.row.cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad() { Row row = { return {[1, 2]}; }; read(row.cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(Row? row) { if (row != null) read(row.cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "typedef<struct> Maybe { pub int[2]? cells; } fn bad(Maybe row) { if (row.cells != null) read(row.cells[0]); }",
			            Code::InvalidStorageReference);
			expectError(start + "fn<int&> bad(Row row) = row.cells[0];", Code::PointerLifetime);
			expectError(start + "fn bad(bool b) { int*? p = null; if (b) { Row row = {[1, 2]}; p = &row.cells[0]; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, TracksNullableCellsBorrowedFromStructArrayFields) {
			const std::string start = "typedef<struct> Row { pub int?[2] cells, pub int?[2] other, pub int? note; } "
			                          "fn clear(int?& n) { n = null; } fn<int> run(Row row, int i, bool again) { Row copy = row; ";
			for (const char *read : { "r", "*p" }) {
				const std::string check = start + "int?& r = row.cells[0]; def p := &row.cells[0]; if (" + read + " != null) { ";
				for (const char *write : { "row = {[null, 2], [3, 4], 5};", "row.cells = [null, 2];", "row.cells[i] = null;", "clear(row.cells[i]);",
				                           "*p = null;", "void later := { row.cells = [null, 2]; }; later;" }) {
					SCOPED_TRACE(std::string(read) + " after " + write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
				EXPECT_NO_THROW(checkSource(check +
				                            "row.other = [null, null]; clear(row.other[i]); clear(row.note); clear(row.cells[1]); "
				                            "copy = row; clear(copy.cells[0]); return " +
				                            read + " + 1; } return 0; }"));
				expectError(check + "while (again) { int n = " + read + " + 1; row.cells = [null, 2]; } } return 0; }", Code::NullablePayloadAccess);
			}
			const std::string joined = start + "def p = if (again) &row.cells[0] else &row.cells[1]; if (*p != null) { ";
			EXPECT_NO_THROW(checkSource(joined + "clear(row.other[i]); return *p + 1; } return 0; }"));
			expectError(joined + "row.cells[1] = null; return *p + 1; } return 0; }", Code::NullablePayloadAccess);
			expectError(start + "def p = if (again) &row.cells[0] else &row.other[0]; if (*p != null) { "
			                    "row.other[0] = null; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(start + "int?& r = row.cells[i]; if (r != null) { row.cells[1] = null; return r + 1; } return 0; }", Code::NullablePayloadAccess);
			expectError(start + "def p = if (again) &row.cells[0] else &copy.cells[0]; if (*p != null) { "
			                    "copy = row; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			EXPECT_NO_THROW(checkSource(start + "if (row.note != null) { clear(row.cells[i]); return row.note + 1; } return 0; }"));
			const std::string loop = "if (r != null) { while (again) { int n = r + 1; *q = null; ";
			const std::string cell = start + "int?& r = row.cells[0]; ";
			EXPECT_NO_THROW(checkSource(cell + "def q := &row.other[0]; " + loop + "} return r + 1; } return 0; }"));
			expectError(cell + "def q := &row.cells[0]; " + loop + "} } return 0; }", Code::NullablePayloadAccess);
			expectError(cell + "def q = &row.other[0]; " + loop + "q = &row.cells[0]; } } return 0; }", Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, BorrowsFixedArrayCellsInIndexedStructRows) {
			const std::string start = "typedef<struct> Row { pub int[2] cells; } typedef<struct> Pair { pub Row left, pub Row right; } "
			                          "fn bump(int& n) { n++; } fn read(final int& n) {} ";
			EXPECT_NO_THROW(checkSource(start + "fn run(Pair[2] pairs, final Row[2] rows, int i, int j) { "
			                                    "int& cell = pairs[i].left.cells[j]; bump(pairs[i].right.cells[j]); "
			                                    "int& view := rows[i].cells[j]; const int* p = &rows[i].cells[j]; read(rows[0].cells[0]); }"));
			expectError(start + "fn bad(final Row[2] rows) { bump(rows[0].cells[1]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(final Row[2] rows) { def p = &rows[0].cells[1]; *p = 2; }", Code::ImmutableBinding);
			expectError(start + "fn bad(Row[] rows) { read(rows[0].cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "fn bad(Row[2]? rows) { if (rows != null) read(rows[0].cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "typedef<struct> Maybe { pub int[2]? cells; } fn bad(Maybe[1] rows) { if (rows[0].cells != null) read(rows[0].cells[0]); }",
			            Code::InvalidStorageReference);
			expectError(start + "fn<Row[1]> copy() = [{[1, 2]}]; fn bad() { read(copy()[0].cells[0]); }", Code::InvalidStorageReference);
			expectError(start + "typedef<class> Box(pub def<Row[1]> rows) { pub operator [](int i) -> Row[1] = rows; } "
			                    "fn bad(Box box) { read(box[0][0].cells[0]); }",
			            Code::InvalidStorageReference);
			expectError(start + "fn<int&> bad(Row[1] rows) = rows[0].cells[0];", Code::PointerLifetime);
			expectError(start + "fn bad(bool b) { int*? p = null; if (b) { Row[1] rows = [{[1, 2]}]; p = &rows[0].cells[0]; } }", Code::PointerLifetime);
		}

		TEST (SemanticStorageReferences, TracksNullableCellsThroughBothFixedIndices) {
			const std::string start = "typedef<struct> Row { pub int?[2] cells, pub int?[2] other; } fn clear(int?& n) { n = null; } "
			                          "fn<int> run(Row[2] rows, int i, int j, bool again) { Row[2] copy = rows; ";
			for (const char *read : { "r", "*p" }) {
				const std::string check = start + "int?& r = rows[0].cells[0]; def p := &rows[0].cells[0]; if (" + read + " != null) { ";
				for (const char *write : { "rows = copy;", "rows[i] = copy[1];", "rows[i].cells = [null, 2];", "rows[0].cells[j] = null;",
				                           "clear(rows[i].cells[j]);", "*p = null;" }) {
					SCOPED_TRACE(std::string(read) + " after " + write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
				EXPECT_NO_THROW(checkSource(check +
				                            "rows[1] = copy[0]; clear(rows[1].cells[j]); clear(rows[i].cells[1]); "
				                            "clear(rows[i].other[j]); copy = rows; clear(copy[0].cells[0]); return " +
				                            read + " + 1; } return 0; }"));
			}
			const std::string joined = start + "def p = if (again) &rows[0].cells[0] else &rows[1].cells[0]; if (*p != null) { ";
			EXPECT_NO_THROW(checkSource(joined + "clear(rows[i].cells[1]); return *p + 1; } return 0; }"));
			expectError(joined + "rows[1].cells = [null, 2]; return *p + 1; } return 0; }", Code::NullablePayloadAccess);
			expectError(start + "int?& r = rows[i].cells[j]; if (r != null) { while (again) { int n = r + 1; rows[0] = copy[0]; } } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, ReplacingFixedCellsInvalidatesTheirNullableBorrows) {
			const std::string start = "fn clear(int?& value) { value = null; } fn<int> run(int?[2] a, bool repeat) { int?[2] copy = a; ";
			for (const char *read : { "r", "*p" }) {
				const std::string check = start + "int?& r = a[0]; def p := &a[0]; if (" + read + " != null) { ";
				for (const char *write : { "a = [null, 2];", "a[0] = null;", "clear(a[0]);", "void later := { a = [null, 2]; }; later;" }) {
					SCOPED_TRACE(std::string(read) + " after " + write);
					expectError(check + write + " return " + read + " + 1; } return 0; }", Code::NullablePayloadAccess);
				}
				EXPECT_NO_THROW(checkSource(check + "copy = [null, 2]; copy[0] = null; clear(copy[0]); return " + read + " + 1; } return 0; }"));
				expectError(check + "while (repeat) { int use = " + read + " + 1; a = [null, 2]; } } return 0; }", Code::NullablePayloadAccess);
			}
			EXPECT_NO_THROW(checkSource("fn<int> run(int?& n, int?[2] a) { int?& cell = a[0]; if (n != null) { a = [null, 2]; return n + 1; } return 0; }"));
			EXPECT_NO_THROW(checkSource(start + "def p = &a[0]; if (repeat) { int?& r = a[1]; p = &r; } "
			                                    "if (*p != null) { copy = [null, 2]; return *p + 1; } return 0; }"));
			expectError(start + "def p = if (repeat) &a[0] else &copy[0]; if (*p != null) { a = [null, 2]; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(start + "def p = if (true) { int?& r = a[0]; &r; } else &a[0]; "
			                    "if (*p != null) { a = [null, 2]; return *p + 1; } return 0; }",
			            Code::NullablePayloadAccess);
			expectError(start + "int?& r = a[0]; def p = &copy[0]; void later := { *p = null; }; p = &a[0]; "
			                    "if (r != null) { later; return r + 1; } return 0; }",
			            Code::NullablePayloadAccess);
		}

		TEST (SemanticStorageReferences, UsesTheTargetPointerWidthAtEachLevel) {
			for (const unsigned bits : { 32u, 64u }) {
				const auto          program = checkSource("fn f(int& n, int**? maybe) { def p = &n; int** pp = &p; }", { .sizeBits = bits });
				const StorageLayout expected{ .size = bits / 8, .alignment = bits / 8 };
				const auto         &signature = program.declarations.at(&program.units.front()->getGlobals().at("f").front());
				EXPECT_EQ(program.storageLayout(signature.parameters.front()), expected);
				unsigned pointers = 0;
				for (const auto &[name, type] : program.localTypes) {
					if (!type.pointer()) continue;
					++pointers;
					EXPECT_EQ(program.storageLayout(type), expected) << name->getLexeme();
				}
				EXPECT_EQ(pointers, 2u);
				const auto &type = signature.parameters.back();
				EXPECT_EQ(type.pointerDepth(), 2u);
				EXPECT_EQ(type.spelling(), "int**?");
				EXPECT_EQ(program.storageLayout(type), (StorageLayout{ .size = 2 * expected.size, .alignment = expected.alignment }));
				EXPECT_EQ(program.storageLayout(type.element()), expected);
			}
		}
	}
}
