; ModuleID = '/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-nsexception-catch.m'
source_filename = "/home/runner/work/MacBridge/MacBridge/tests/programs/agent-g/agent-g-nsexception-catch.m"
target datalayout = "e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-Fn32"
target triple = "arm64-apple-macosx11.0.0"

%struct._class_t = type { ptr, ptr, ptr, ptr, ptr }
%struct.__builtin_NSString = type { ptr, ptr, i32 }
%struct._objc_typeinfo = type { ptr, ptr, ptr }

@"OBJC_CLASS_$_NSException" = external global %struct._class_t
@"OBJC_CLASSLIST_REFERENCES_$_" = internal global ptr @"OBJC_CLASS_$_NSException", section "__DATA,__objc_classrefs,regular,no_dead_strip", align 8
@"OBJC_CLASS_$_NSConstantString" = external global %struct._class_t
@.str = private unnamed_addr constant [10 x i8] c"CatchName\00", align 1
@_unnamed_nsstring_ = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str, i32 9 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@.str.1 = private unnamed_addr constant [12 x i8] c"CatchReason\00", align 1
@_unnamed_nsstring_.2 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.1, i32 11 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_ = private unnamed_addr constant [35 x i8] c"exceptionWithName:reason:userInfo:\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_ = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@objc_ehtype_vtable = external global ptr
@OBJC_CLASS_NAME_ = private unnamed_addr constant [12 x i8] c"NSException\00", section "__TEXT,__objc_classname,cstring_literals", align 1
@"OBJC_EHTYPE_$_NSException" = weak global %struct._objc_typeinfo { ptr getelementptr inbounds (ptr, ptr @objc_ehtype_vtable, i32 2), ptr @OBJC_CLASS_NAME_, ptr @"OBJC_CLASS_$_NSException" }, align 8
@OBJC_METH_VAR_NAME_.3 = private unnamed_addr constant [5 x i8] c"name\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_.4 = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_.3, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_.5 = private unnamed_addr constant [7 x i8] c"reason\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_.6 = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_.5, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_.7 = private unnamed_addr constant [17 x i8] c"isEqualToString:\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_.8 = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_.7, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@.str.9 = private unnamed_addr constant [10 x i8] c"RaiseName\00", align 1
@_unnamed_nsstring_.10 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.9, i32 9 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@.str.11 = private unnamed_addr constant [12 x i8] c"RaiseReason\00", align 1
@_unnamed_nsstring_.12 = private constant %struct.__builtin_NSString { ptr @"OBJC_CLASS_$_NSConstantString", ptr @.str.11, i32 11 }, section "__DATA,__objc_stringobj,regular,no_dead_strip", align 8
@OBJC_METH_VAR_NAME_.13 = private unnamed_addr constant [6 x i8] c"raise\00", section "__TEXT,__objc_methname,cstring_literals", align 1
@OBJC_SELECTOR_REFERENCES_.14 = internal externally_initialized global ptr @OBJC_METH_VAR_NAME_.13, section "__DATA,__objc_selrefs,literal_pointers,no_dead_strip", align 8
@.str.15 = private unnamed_addr constant [30 x i8] c"OK agent-g-nsexception-catch\0A\00", align 1
@.str.16 = private unnamed_addr constant [18 x i8] c"nsexception-catch\00", align 1
@.str.17 = private unnamed_addr constant [6 x i8] c"FAIL \00", align 1
@.str.18 = private unnamed_addr constant [2 x i8] c" \00", align 1
@llvm.compiler.used = appending global [12 x ptr] [ptr @"OBJC_CLASSLIST_REFERENCES_$_", ptr @OBJC_METH_VAR_NAME_, ptr @OBJC_SELECTOR_REFERENCES_, ptr @OBJC_CLASS_NAME_, ptr @OBJC_METH_VAR_NAME_.3, ptr @OBJC_SELECTOR_REFERENCES_.4, ptr @OBJC_METH_VAR_NAME_.5, ptr @OBJC_SELECTOR_REFERENCES_.6, ptr @OBJC_METH_VAR_NAME_.7, ptr @OBJC_SELECTOR_REFERENCES_.8, ptr @OBJC_METH_VAR_NAME_.13, ptr @OBJC_SELECTOR_REFERENCES_.14], section "llvm.metadata"

; Function Attrs: noinline optnone
define i32 @main() #0 personality ptr @__objc_personality_v0 {
  %1 = alloca i32, align 4
  %2 = alloca ptr, align 8
  %3 = alloca ptr, align 8
  %4 = alloca ptr, align 8
  %5 = alloca i32, align 4
  %6 = alloca ptr, align 8
  %7 = alloca ptr, align 8
  %8 = alloca i1, align 1
  %9 = alloca i32, align 4
  %10 = alloca i32, align 4
  %11 = alloca ptr, align 8
  %12 = alloca ptr, align 8
  %13 = alloca ptr, align 8
  %14 = alloca i1, align 1
  store i32 0, ptr %1, align 4
  %15 = load ptr, ptr @"OBJC_CLASSLIST_REFERENCES_$_", align 8
  %16 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_, align 8, !invariant.load !10
  %17 = call ptr @objc_msgSend(ptr noundef %15, ptr noundef %16, ptr noundef @_unnamed_nsstring_, ptr noundef @_unnamed_nsstring_.2, ptr noundef null) #5
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %18 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %17) #2
  store ptr %18, ptr %2, align 8
  store ptr null, ptr %3, align 8
  %19 = load ptr, ptr %2, align 8
  %20 = call ptr @llvm.objc.retainAutorelease(ptr %19) #2
  invoke void @objc_exception_throw(ptr %20) #6
          to label %21 unwind label %22

21:                                               ; preds = %0
  unreachable

22:                                               ; preds = %0
  %23 = landingpad { ptr, i32 }
          catch ptr @"OBJC_EHTYPE_$_NSException"
  %24 = extractvalue { ptr, i32 } %23, 0
  store ptr %24, ptr %4, align 8
  %25 = extractvalue { ptr, i32 } %23, 1
  store i32 %25, ptr %5, align 4
  br label %26

26:                                               ; preds = %22
  %27 = load i32, ptr %5, align 4
  %28 = call i32 @llvm.eh.typeid.for.p0(ptr @"OBJC_EHTYPE_$_NSException") #2
  %29 = icmp eq i32 %27, %28
  br i1 %29, label %30, label %133

30:                                               ; preds = %26
  %31 = load ptr, ptr %4, align 8
  %32 = call ptr @objc_begin_catch(ptr %31) #2
  %33 = call ptr @llvm.objc.retain(ptr %32) #2
  store ptr %33, ptr %6, align 8
  %34 = load ptr, ptr %6, align 8
  %35 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.4, align 8, !invariant.load !10
  %36 = invoke ptr @objc_msgSend(ptr noundef %34, ptr noundef %35) #5
          to label %37 unwind label %61

37:                                               ; preds = %30
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %38 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %36) #2
  %39 = load ptr, ptr %3, align 8
  store ptr %38, ptr %3, align 8
  call void @llvm.objc.release(ptr %39) #2, !clang.imprecise_release !10
  %40 = load ptr, ptr %6, align 8
  %41 = load ptr, ptr %2, align 8
  %42 = icmp eq ptr %40, %41
  store i1 false, ptr %8, align 1
  br i1 %42, label %43, label %54

43:                                               ; preds = %37
  %44 = load ptr, ptr %6, align 8
  %45 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.6, align 8, !invariant.load !10
  %46 = invoke ptr @objc_msgSend(ptr noundef %44, ptr noundef %45) #5
          to label %47 unwind label %61

47:                                               ; preds = %43
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %48 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %46) #2
  store ptr %48, ptr %7, align 8
  store i1 true, ptr %8, align 1
  %49 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.8, align 8, !invariant.load !10
  %50 = invoke signext i8 @objc_msgSend(ptr noundef %48, ptr noundef %49, ptr noundef @_unnamed_nsstring_.2) #5
          to label %51 unwind label %61

51:                                               ; preds = %47
  %52 = sext i8 %50 to i32
  %53 = icmp ne i32 %52, 0
  br label %54

54:                                               ; preds = %51, %37
  %55 = phi i1 [ false, %37 ], [ %53, %51 ]
  %56 = zext i1 %55 to i32
  store i32 %56, ptr %1, align 4
  %57 = load i1, ptr %8, align 1
  br i1 %57, label %58, label %60

58:                                               ; preds = %54
  %59 = load ptr, ptr %7, align 8
  call void @llvm.objc.release(ptr %59) #2, !clang.imprecise_release !10
  br label %60

60:                                               ; preds = %58, %54
  call void @llvm.objc.storeStrong(ptr %6, ptr null) #2
  call void @objc_end_catch() #2
  br label %65

61:                                               ; preds = %47, %43, %30
  %62 = landingpad { ptr, i32 }
          cleanup
  %63 = extractvalue { ptr, i32 } %62, 0
  store ptr %63, ptr %4, align 8
  %64 = extractvalue { ptr, i32 } %62, 1
  store i32 %64, ptr %5, align 4
  call void @objc_end_catch() #2
  br label %133

65:                                               ; preds = %60
  %66 = load ptr, ptr %3, align 8
  %67 = icmp ne ptr %66, null
  br i1 %67, label %68, label %74

68:                                               ; preds = %65
  %69 = load ptr, ptr %3, align 8
  %70 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.8, align 8, !invariant.load !10
  %71 = call signext i8 @objc_msgSend(ptr noundef %69, ptr noundef %70, ptr noundef @_unnamed_nsstring_) #5
  %72 = sext i8 %71 to i32
  %73 = icmp ne i32 %72, 0
  br label %74

74:                                               ; preds = %68, %65
  %75 = phi i1 [ false, %65 ], [ %73, %68 ]
  %76 = zext i1 %75 to i32
  store i32 %76, ptr %9, align 4
  store i32 0, ptr %10, align 4
  %77 = load ptr, ptr @"OBJC_CLASSLIST_REFERENCES_$_", align 8
  %78 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_, align 8, !invariant.load !10
  %79 = call ptr @objc_msgSend(ptr noundef %77, ptr noundef %78, ptr noundef @_unnamed_nsstring_.10, ptr noundef @_unnamed_nsstring_.12, ptr noundef null) #5
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %80 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %79) #2
  store ptr %80, ptr %11, align 8
  %81 = load ptr, ptr %11, align 8
  %82 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.14, align 8, !invariant.load !10
  invoke void @objc_msgSend(ptr noundef %81, ptr noundef %82) #5
          to label %83 unwind label %94

83:                                               ; preds = %74
  store i32 -1, ptr %10, align 4
  br label %84

84:                                               ; preds = %83, %126
  %85 = load i32, ptr %1, align 4
  %86 = icmp ne i32 %85, 0
  br i1 %86, label %87, label %131

87:                                               ; preds = %84
  %88 = load i32, ptr %9, align 4
  %89 = icmp ne i32 %88, 0
  br i1 %89, label %90, label %131

90:                                               ; preds = %87
  %91 = load i32, ptr %10, align 4
  %92 = icmp ne i32 %91, 0
  br i1 %92, label %93, label %131

93:                                               ; preds = %90
  call void @mb_puts(ptr noundef @.str.15) #5
  br label %132

94:                                               ; preds = %74
  %95 = landingpad { ptr, i32 }
          catch ptr @"OBJC_EHTYPE_$_NSException"
  %96 = extractvalue { ptr, i32 } %95, 0
  store ptr %96, ptr %4, align 8
  %97 = extractvalue { ptr, i32 } %95, 1
  store i32 %97, ptr %5, align 4
  br label %98

98:                                               ; preds = %94
  %99 = load i32, ptr %5, align 4
  %100 = call i32 @llvm.eh.typeid.for.p0(ptr @"OBJC_EHTYPE_$_NSException") #2
  %101 = icmp eq i32 %99, %100
  br i1 %101, label %102, label %133

102:                                              ; preds = %98
  %103 = load ptr, ptr %4, align 8
  %104 = call ptr @objc_begin_catch(ptr %103) #2
  %105 = call ptr @llvm.objc.retain(ptr %104) #2
  store ptr %105, ptr %12, align 8
  %106 = load ptr, ptr %12, align 8
  %107 = load ptr, ptr %11, align 8
  %108 = icmp eq ptr %106, %107
  store i1 false, ptr %14, align 1
  br i1 %108, label %109, label %120

109:                                              ; preds = %102
  %110 = load ptr, ptr %12, align 8
  %111 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.4, align 8, !invariant.load !10
  %112 = invoke ptr @objc_msgSend(ptr noundef %110, ptr noundef %111) #5
          to label %113 unwind label %127

113:                                              ; preds = %109
  call void asm sideeffect "mov\09fp, fp\09\09// marker for objc_retainAutoreleaseReturnValue", ""()
  %114 = call ptr @llvm.objc.retainAutoreleasedReturnValue(ptr %112) #2
  store ptr %114, ptr %13, align 8
  store i1 true, ptr %14, align 1
  %115 = load ptr, ptr @OBJC_SELECTOR_REFERENCES_.8, align 8, !invariant.load !10
  %116 = invoke signext i8 @objc_msgSend(ptr noundef %114, ptr noundef %115, ptr noundef @_unnamed_nsstring_.10) #5
          to label %117 unwind label %127

117:                                              ; preds = %113
  %118 = sext i8 %116 to i32
  %119 = icmp ne i32 %118, 0
  br label %120

120:                                              ; preds = %117, %102
  %121 = phi i1 [ false, %102 ], [ %119, %117 ]
  %122 = zext i1 %121 to i32
  store i32 %122, ptr %10, align 4
  %123 = load i1, ptr %14, align 1
  br i1 %123, label %124, label %126

124:                                              ; preds = %120
  %125 = load ptr, ptr %13, align 8
  call void @llvm.objc.release(ptr %125) #2, !clang.imprecise_release !10
  br label %126

126:                                              ; preds = %124, %120
  call void @llvm.objc.storeStrong(ptr %12, ptr null) #2
  call void @objc_end_catch() #2
  br label %84

127:                                              ; preds = %113, %109
  %128 = landingpad { ptr, i32 }
          cleanup
  %129 = extractvalue { ptr, i32 } %128, 0
  store ptr %129, ptr %4, align 8
  %130 = extractvalue { ptr, i32 } %128, 1
  store i32 %130, ptr %5, align 4
  call void @objc_end_catch() #2
  br label %133

131:                                              ; preds = %90, %87, %84
  call void @mb_fail(ptr noundef @.str.16, i32 noundef 1) #5
  br label %132

132:                                              ; preds = %131, %93
  call void @llvm.objc.storeStrong(ptr %11, ptr null) #2
  call void @llvm.objc.storeStrong(ptr %3, ptr null) #2
  call void @llvm.objc.storeStrong(ptr %2, ptr null) #2
  ret i32 0

133:                                              ; preds = %127, %98, %61, %26
  %134 = load ptr, ptr %4, align 8
  %135 = load i32, ptr %5, align 4
  %136 = insertvalue { ptr, i32 } poison, ptr %134, 0
  %137 = insertvalue { ptr, i32 } %136, i32 %135, 1
  resume { ptr, i32 } %137
}

; Function Attrs: nonlazybind
declare ptr @objc_msgSend(ptr, ptr, ...) #1

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutoreleasedReturnValue(ptr) #2

declare ptr @objc_begin_catch(ptr)

declare void @objc_end_catch()

declare void @objc_exception_rethrow()

; Function Attrs: nounwind
declare ptr @llvm.objc.retainAutorelease(ptr returned) #2

declare void @objc_exception_throw(ptr)

declare i32 @__objc_personality_v0(...)

; Function Attrs: nounwind memory(none)
declare i32 @llvm.eh.typeid.for.p0(ptr) #3

; Function Attrs: nounwind
declare ptr @llvm.objc.retain(ptr returned) #2

; Function Attrs: nounwind
declare void @llvm.objc.release(ptr) #2

; Function Attrs: nounwind
declare void @llvm.objc.storeStrong(ptr, ptr) #2

; Function Attrs: noinline optnone
define internal void @mb_puts(ptr noundef %0) #0 {
  %2 = alloca ptr, align 8
  store ptr %0, ptr %2, align 8
  %3 = load ptr, ptr %2, align 8
  %4 = load ptr, ptr %2, align 8
  %5 = call i64 @mb_strlen(ptr noundef %4) #5
  call void @mb_write(ptr noundef %3, i64 noundef %5) #5
  ret void
}

; Function Attrs: noinline optnone
define internal void @mb_fail(ptr noundef %0, i32 noundef %1) #0 {
  %3 = alloca ptr, align 8
  %4 = alloca i32, align 4
  %5 = alloca [2 x i8], align 1
  %6 = alloca [3 x i8], align 1
  store ptr %0, ptr %3, align 8
  store i32 %1, ptr %4, align 4
  call void @mb_puts(ptr noundef @.str.17) #5
  %7 = load ptr, ptr %3, align 8
  call void @mb_puts(ptr noundef %7) #5
  call void @mb_puts(ptr noundef @.str.18) #5
  %8 = load i32, ptr %4, align 4
  %9 = icmp sge i32 %8, 10
  br i1 %9, label %10, label %17

10:                                               ; preds = %2
  %11 = load i32, ptr %4, align 4
  %12 = sdiv i32 %11, 10
  %13 = add nsw i32 48, %12
  %14 = trunc i32 %13 to i8
  store i8 %14, ptr %5, align 1
  %15 = getelementptr inbounds i8, ptr %5, i64 1
  store i8 0, ptr %15, align 1
  %16 = getelementptr inbounds [2 x i8], ptr %5, i64 0, i64 0
  call void @mb_puts(ptr noundef %16) #5
  br label %17

17:                                               ; preds = %10, %2
  %18 = load i32, ptr %4, align 4
  %19 = srem i32 %18, 10
  %20 = add nsw i32 48, %19
  %21 = trunc i32 %20 to i8
  store i8 %21, ptr %6, align 1
  %22 = getelementptr inbounds i8, ptr %6, i64 1
  store i8 10, ptr %22, align 1
  %23 = getelementptr inbounds i8, ptr %6, i64 2
  store i8 0, ptr %23, align 1
  %24 = getelementptr inbounds [3 x i8], ptr %6, i64 0, i64 0
  call void @mb_puts(ptr noundef %24) #5
  %25 = load i32, ptr %4, align 4
  call void @mb_exit(i32 noundef %25) #5
  ret void
}

; Function Attrs: noinline optnone
define internal void @mb_write(ptr noundef %0, i64 noundef %1) #0 {
  %3 = alloca ptr, align 8
  %4 = alloca i64, align 8
  store ptr %0, ptr %3, align 8
  store i64 %1, ptr %4, align 8
  %5 = load ptr, ptr %3, align 8
  %6 = ptrtoint ptr %5 to i64
  %7 = load i64, ptr %4, align 8
  %8 = call i64 @mb_syscall(i64 noundef 4, i64 noundef 1, i64 noundef %6, i64 noundef %7) #5
  ret void
}

; Function Attrs: noinline nounwind optnone
define internal i64 @mb_strlen(ptr noundef %0) #4 {
  %2 = alloca ptr, align 8
  %3 = alloca i64, align 8
  store ptr %0, ptr %2, align 8
  store i64 0, ptr %3, align 8
  br label %4

4:                                                ; preds = %10, %1
  %5 = load ptr, ptr %2, align 8
  %6 = load i64, ptr %3, align 8
  %7 = getelementptr inbounds nuw i8, ptr %5, i64 %6
  %8 = load i8, ptr %7, align 1
  %9 = icmp ne i8 %8, 0
  br i1 %9, label %10, label %13

10:                                               ; preds = %4
  %11 = load i64, ptr %3, align 8
  %12 = add i64 %11, 1
  store i64 %12, ptr %3, align 8
  br label %4, !llvm.loop !11

13:                                               ; preds = %4
  %14 = load i64, ptr %3, align 8
  ret i64 %14
}

; Function Attrs: noinline nounwind optnone
define internal i64 @mb_syscall(i64 noundef %0, i64 noundef %1, i64 noundef %2, i64 noundef %3) #4 {
  %5 = alloca i64, align 8
  %6 = alloca i64, align 8
  %7 = alloca i64, align 8
  %8 = alloca i64, align 8
  %9 = alloca i64, align 8
  %10 = alloca i64, align 8
  %11 = alloca i64, align 8
  %12 = alloca i64, align 8
  store i64 %0, ptr %5, align 8
  store i64 %1, ptr %6, align 8
  store i64 %2, ptr %7, align 8
  store i64 %3, ptr %8, align 8
  %13 = load i64, ptr %5, align 8
  %14 = or i64 33554432, %13
  store i64 %14, ptr %9, align 8
  %15 = load i64, ptr %6, align 8
  store i64 %15, ptr %10, align 8
  %16 = load i64, ptr %7, align 8
  store i64 %16, ptr %11, align 8
  %17 = load i64, ptr %8, align 8
  store i64 %17, ptr %12, align 8
  %18 = load i64, ptr %10, align 8
  %19 = load i64, ptr %9, align 8
  %20 = load i64, ptr %11, align 8
  %21 = load i64, ptr %12, align 8
  %22 = call i64 asm sideeffect "svc #0x80", "={x0},{x16},{x1},{x2},{x0},~{memory},~{cc}"(i64 %19, i64 %20, i64 %21, i64 %18) #2, !srcloc !13
  store i64 %22, ptr %10, align 8
  %23 = load i64, ptr %10, align 8
  ret i64 %23
}

; Function Attrs: noinline nounwind optnone
define internal void @mb_exit(i32 noundef %0) #4 {
  %2 = alloca i32, align 4
  store i32 %0, ptr %2, align 4
  %3 = load i32, ptr %2, align 4
  %4 = sext i32 %3 to i64
  %5 = call i64 @mb_syscall(i64 noundef 1, i64 noundef %4, i64 noundef 0, i64 noundef 0) #5
  br label %6

6:                                                ; preds = %6, %1
  br label %6
}

attributes #0 = { noinline optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
attributes #1 = { nonlazybind }
attributes #2 = { nounwind }
attributes #3 = { nounwind memory(none) }
attributes #4 = { noinline nounwind optnone "frame-pointer"="non-leaf" "no-builtins" "no-trapping-math"="true" "stack-protector-buffer-size"="8" "target-cpu"="apple-m1" "target-features"="+aes,+altnzcv,+ccdp,+ccidx,+ccpp,+complxnum,+crc,+dit,+dotprod,+flagm,+fp-armv8,+fp16fml,+fptoint,+fullfp16,+jsconv,+lse,+neon,+pauth,+perfmon,+predres,+ras,+rcpc,+rdm,+sb,+sha2,+sha3,+specrestrict,+ssbs,+v8.1a,+v8.2a,+v8.3a,+v8.4a,+v8a" }
attributes #5 = { nobuiltin "no-builtins" }
attributes #6 = { noreturn }

!llvm.module.flags = !{!0, !1, !2, !3, !4, !5, !6, !7, !8}
!llvm.ident = !{!9}

!0 = !{i32 1, !"Objective-C Version", i32 2}
!1 = !{i32 1, !"Objective-C Image Info Version", i32 0}
!2 = !{i32 1, !"Objective-C Image Info Section", !"__DATA,__objc_imageinfo,regular,no_dead_strip"}
!3 = !{i32 1, !"Objective-C Garbage Collection", i8 0}
!4 = !{i32 1, !"Objective-C Class Properties", i32 64}
!5 = !{i32 1, !"Objective-C Enforce ClassRO Pointer Signing", i8 0}
!6 = !{i32 1, !"wchar_size", i32 4}
!7 = !{i32 8, !"PIC Level", i32 2}
!8 = !{i32 7, !"frame-pointer", i32 1}
!9 = !{!"Ubuntu clang version 21.1.8 (6ubuntu1)"}
!10 = !{}
!11 = distinct !{!11, !12}
!12 = !{!"llvm.loop.mustprogress"}
!13 = !{i64 26887}
