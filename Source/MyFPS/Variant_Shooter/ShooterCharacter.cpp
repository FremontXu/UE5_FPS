// Copyright Epic Games, Inc. All Rights Reserved.


#include "ShooterCharacter.h"
#include "ShooterWeapon.h"
#include "EnhancedInputComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/PawnNoiseEmitterComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Camera/CameraComponent.h"
#include "TimerManager.h"
#include "ShooterGameMode.h"
#include "Net/UnrealNetwork.h"

AShooterCharacter::AShooterCharacter()
{
	bReplicates = true;
	PrimaryActorTick.bCanEverTick = true;
	// create the noise emitter component
	PawnNoiseEmitter = CreateDefaultSubobject<UPawnNoiseEmitterComponent>(TEXT("Pawn Noise Emitter"));

	// configure movement
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 600.0f, 0.0f);

	// 获取默认胶囊体高度（初始化OriginalCapsuleHalfHeight）
	if (GetCapsuleComponent())
	{
		OriginalCapsuleHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	}
}

void AShooterCharacter::GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AShooterCharacter, bCrouching);
	DOREPLIFETIME(AShooterCharacter, bSprinting);
}

void AShooterCharacter::BeginPlay()
{
	Super::BeginPlay();

	// reset HP to max
	CurrentHP = MaxHP;

	// update the HUD
	OnDamaged.Broadcast(1.0f);

	// initialize sprint meter to max
	SprintMeter = SprintTime;

	// Initialize the walk speed
	GetCharacterMovement()->MaxWalkSpeed = WalkSpeed;

	// start the sprint tick timer
	GetWorld()->GetTimerManager().SetTimer(SprintTimer, this, &AShooterCharacter::SprintFixedTick, SprintFixedTickTime,
	                                       true);

	// 确认原始胶囊体高度（防止构造函数中未初始化）
	if (GetCapsuleComponent() && OriginalCapsuleHalfHeight <= 0.0f)
	{
		OriginalCapsuleHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	}
}

void AShooterCharacter::EndPlay(EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	// clear the respawn timer
	GetWorld()->GetTimerManager().ClearTimer(RespawnTimer);
}

void AShooterCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// base class handles move, aim and jump inputs
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		// Sprinting
		EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Started, this,
		                                   &AShooterCharacter::DoStartSprint);
		EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Completed, this,
		                                   &AShooterCharacter::DoEndSprint);
		// Crouching
		EnhancedInputComponent->BindAction(CrouchAction, ETriggerEvent::Triggered, this,
		                                   &AShooterCharacter::OnCrouchStart);

		// Firing
		EnhancedInputComponent->BindAction(FireAction, ETriggerEvent::Started, this, &AShooterCharacter::DoStartFiring);
		EnhancedInputComponent->BindAction(FireAction, ETriggerEvent::Completed, this,
		                                   &AShooterCharacter::DoStopFiring);

		// Switch weapon
		EnhancedInputComponent->BindAction(SwitchWeaponAction, ETriggerEvent::Triggered, this,
		                                   &AShooterCharacter::DoSwitchWeapon);
	}
}

float AShooterCharacter::TakeDamage(float Damage, struct FDamageEvent const& DamageEvent, AController* EventInstigator,
                                    AActor* DamageCauser)
{
	// ignore if already dead
	if (CurrentHP <= 0.0f)
	{
		return 0.0f;
	}

	// Reduce HP
	CurrentHP -= Damage;

	// Have we depleted HP?
	if (CurrentHP <= 0.0f)
	{
		Die();
	}

	// update the HUD
	OnDamaged.Broadcast(FMath::Max(0.0f, CurrentHP / MaxHP));

	return Damage;
}

void AShooterCharacter::DoStartFiring()
{
	// fire the current weapon
	if (CurrentWeapon)
	{
		CurrentWeapon->StartFiring();
	}
}

void AShooterCharacter::DoStopFiring()
{
	// stop firing the current weapon
	if (CurrentWeapon)
	{
		CurrentWeapon->StopFiring();
	}
}

void AShooterCharacter::DoSwitchWeapon()
{
	// ensure we have at least two weapons two switch between
	if (OwnedWeapons.Num() > 1)
	{
		// deactivate the old weapon
		CurrentWeapon->DeactivateWeapon();

		// find the index of the current weapon in the owned list
		int32 WeaponIndex = OwnedWeapons.Find(CurrentWeapon);

		// is this the last weapon?
		if (WeaponIndex == OwnedWeapons.Num() - 1)
		{
			// loop back to the beginning of the array
			WeaponIndex = 0;
		}
		else
		{
			// select the next weapon index
			++WeaponIndex;
		}

		// set the new weapon as current
		CurrentWeapon = OwnedWeapons[WeaponIndex];

		// activate the new weapon
		CurrentWeapon->ActivateWeapon();
	}
}

void AShooterCharacter::AttachWeaponMeshes(AShooterWeapon* Weapon)
{
	const FAttachmentTransformRules AttachmentRule(EAttachmentRule::SnapToTarget, false);

	// attach the weapon actor
	Weapon->AttachToActor(this, AttachmentRule);

	// attach the weapon meshes
	Weapon->GetFirstPersonMesh()->AttachToComponent(GetFirstPersonMesh(), AttachmentRule, FirstPersonWeaponSocket);
	Weapon->GetThirdPersonMesh()->AttachToComponent(GetMesh(), AttachmentRule, FirstPersonWeaponSocket);
}

void AShooterCharacter::PlayFiringMontage(UAnimMontage* Montage)
{
}

void AShooterCharacter::AddWeaponRecoil(float Recoil)
{
	// apply the recoil as pitch input
	AddControllerPitchInput(Recoil);
}

void AShooterCharacter::UpdateWeaponHUD(int32 CurrentAmmo, int32 MagazineSize)
{
	OnBulletCountUpdated.Broadcast(MagazineSize, CurrentAmmo);
}

FVector AShooterCharacter::GetWeaponTargetLocation()
{
	// trace ahead from the camera viewpoint
	FHitResult OutHit;

	const FVector Start = GetFirstPersonCameraComponent()->GetComponentLocation();
	const FVector End = Start + (GetFirstPersonCameraComponent()->GetForwardVector() * MaxAimDistance);

	FCollisionQueryParams QueryParams;
	QueryParams.AddIgnoredActor(this);

	GetWorld()->LineTraceSingleByChannel(OutHit, Start, End, ECC_Visibility, QueryParams);

	// return either the impact point or the trace end
	return OutHit.bBlockingHit ? OutHit.ImpactPoint : OutHit.TraceEnd;
}

void AShooterCharacter::AddWeaponClass(const TSubclassOf<AShooterWeapon>& WeaponClass)
{
	// do we already own this weapon?
	AShooterWeapon* OwnedWeapon = FindWeaponOfType(WeaponClass);

	if (!OwnedWeapon)
	{
		// spawn the new weapon
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = this;
		SpawnParams.Instigator = this;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		SpawnParams.TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot;

		AShooterWeapon* AddedWeapon = GetWorld()->SpawnActor<AShooterWeapon>(
			WeaponClass, GetActorTransform(), SpawnParams);

		if (AddedWeapon)
		{
			// add the weapon to the owned list
			OwnedWeapons.Add(AddedWeapon);

			// if we have an existing weapon, deactivate it
			if (CurrentWeapon)
			{
				CurrentWeapon->DeactivateWeapon();
			}

			// switch to the new weapon
			CurrentWeapon = AddedWeapon;
			CurrentWeapon->ActivateWeapon();
		}
	}
}

void AShooterCharacter::OnWeaponActivated(AShooterWeapon* Weapon)
{
	// update the bullet counter
	OnBulletCountUpdated.Broadcast(Weapon->GetMagazineSize(), Weapon->GetBulletCount());

	// set the character mesh AnimInstances
	GetFirstPersonMesh()->SetAnimInstanceClass(Weapon->GetFirstPersonAnimInstanceClass());
	GetMesh()->SetAnimInstanceClass(Weapon->GetThirdPersonAnimInstanceClass());
}

void AShooterCharacter::OnWeaponDeactivated(AShooterWeapon* Weapon)
{
	// unused
}

void AShooterCharacter::OnSemiWeaponRefire()
{
	// unused
}

AShooterWeapon* AShooterCharacter::FindWeaponOfType(TSubclassOf<AShooterWeapon> WeaponClass) const
{
	// check each owned weapon
	for (AShooterWeapon* Weapon : OwnedWeapons)
	{
		if (Weapon->IsA(WeaponClass))
		{
			return Weapon;
		}
	}

	// weapon not found
	return nullptr;
}

void AShooterCharacter::Die()
{
	// deactivate the weapon
	if (IsValid(CurrentWeapon))
	{
		CurrentWeapon->DeactivateWeapon();
	}

	// increment the team score
	if (AShooterGameMode* GM = Cast<AShooterGameMode>(GetWorld()->GetAuthGameMode()))
	{
		GM->IncrementTeamScore(TeamByte);
	}

	// stop character movement
	GetCharacterMovement()->StopMovementImmediately();

	// disable controls
	DisableInput(nullptr);

	// reset the bullet counter UI
	OnBulletCountUpdated.Broadcast(0, 0);

	// call the BP handler
	BP_OnDeath();

	// schedule character respawn
	GetWorld()->GetTimerManager().SetTimer(RespawnTimer, this, &AShooterCharacter::OnRespawn, RespawnTime, false);
}

void AShooterCharacter::OnRespawn()
{
	// destroy the character to force the PC to respawn
	Destroy();
}

/** -------------------------------Sprint----------------------------------------------- */

void AShooterCharacter::DoStartSprint()
{
	if (!HasAuthority() && IsLocallyControlled())
	{
		Server_ToggleSprint();
		UE_LOG(LogTemp, Log, TEXT("Sprint : begin"));
	}
}

void AShooterCharacter::DoEndSprint()
{
	if (!HasAuthority() && IsLocallyControlled())
	{
		Server_ToggleSprint();
		UE_LOG(LogTemp, Log, TEXT("Sprint : end"));
	}
}

void AShooterCharacter::SprintFixedTick()
{
	// are we out of recovery, still have stamina and are moving faster than our walk speed?
	if (bSprinting && !bRecovering && GetVelocity().Length() > WalkSpeed)
	{
		// do we still have meter to burn?
		if (SprintMeter > 0.0f)
		{
			// update the sprint meter
			SprintMeter = FMath::Max(SprintMeter - SprintFixedTickTime, 0.0f);

			// have we run out of stamina?
			if (SprintMeter <= 0.0f)
			{
				// raise the recovering flag
				bRecovering = true;
				OnRecoverStateChanged.Broadcast(true);

				// set the recovering walk speed
				GetCharacterMovement()->MaxWalkSpeed = RecoveringWalkSpeed;
			}
		}
	}
	else
	{
		// recover stamina
		SprintMeter = FMath::Min(SprintMeter + SprintFixedTickTime, SprintTime);

		if (SprintMeter >= RecoveryTime)
		{
			// lower the recovering flag
			bRecovering = false;
			OnRecoverStateChanged.Broadcast(false);

			// set the walk or sprint speed depending on whether the sprint button is down
			GetCharacterMovement()->MaxWalkSpeed = bSprinting ? SprintSpeed : WalkSpeed;

			// update the sprint state depending on whether the button is down or not
			OnSprintStateChanged.Broadcast(bSprinting);
		}
	}
	// broadcast the sprint meter updated delegate
	OnSprintMeterUpdated.Broadcast(SprintMeter / SprintTime);
}

void AShooterCharacter::OnRep_IsSprinting()
{
	SpeedChange(bSprinting);
}

void AShooterCharacter::SpeedChange(bool ShouldSprint)
{
	if (ShouldSprint)
	{
		// set the sprinting flag
		bSprinting = true;

		// are we out of recovery mode?
		if (!bRecovering)
		{
			// set the sprint walk speed
			GetCharacterMovement()->MaxWalkSpeed = SprintSpeed;

			// call the sprint state changed delegate
			OnSprintStateChanged.Broadcast(true);

			bCrouching = false;
			ApplyCrouchPhysics(false);
		}
	}
	else
	{
		// set the sprinting flag
		bSprinting = false;

		// are we out of recovery mode?
		if (!bRecovering)
		{
			// set the default walk speed
			GetCharacterMovement()->MaxWalkSpeed = WalkSpeed;

			// call the sprint state changed delegate
			OnSprintStateChanged.Broadcast(false);
		}
	}
}

void AShooterCharacter::Server_ToggleSprint_Implementation()
{
	bSprinting = !bSprinting;
	SpeedChange(bSprinting);
}

bool AShooterCharacter::Server_ToggleSprint_Validate()
{
	return !IsDead();
}

/** -------------------------------Crouch----------------------------------------------- */

void AShooterCharacter::OnCrouchStart()
{
	if (!HasAuthority() && IsLocallyControlled())
	{
		Server_ToggleCrouch();
		UE_LOG(LogTemp, Log, TEXT("Crouch : %s"), (bCrouching ? TEXT("true") : TEXT("false")));
	}
}

void AShooterCharacter::Server_ToggleCrouch_Implementation()
{
	bCrouching = !bCrouching;
	ApplyCrouchPhysics(bCrouching);
}

bool AShooterCharacter::Server_ToggleCrouch_Validate()
{
	return !IsDead();
}

void AShooterCharacter::OnRep_IsCrouching()
{
	ApplyCrouchPhysics(bCrouching);
}

void AShooterCharacter::ApplyCrouchPhysics(bool bShouldCrouch)
{
	if (!GetCapsuleComponent() || !GetCharacterMovement()) return;

	// 1. 调整胶囊体高度（平滑过渡）
	// float TargetHalfHeight = bShouldCrouch ? CrouchCapsuleHalfHeight : OriginalCapsuleHalfHeight;
	// GetCapsuleComponent()->SetCapsuleHalfHeight(TargetHalfHeight);
	//
	// FVector NewLocation = GetActorLocation();
	// NewLocation.Z += bShouldCrouch ? MeshZOffset:-MeshZOffset;
	// GetMesh()->SetRelativeLocation(NewLocation);
	// GetFirstPersonMesh()->SetRelativeLocation(-NewLocation);

	// 2. 调整移动速度
	float TargetSpeed = bShouldCrouch ? CrouchSpeed : WalkSpeed;
	GetCharacterMovement()->MaxWalkSpeed = TargetSpeed;

	// 3. 调整相机位置
	// if (UCameraComponent* FirstPersonCamera = GetFirstPersonCameraComponent())
	// {
	// 	FVector CameraOffset = FirstPersonCamera->GetRelativeLocation();
	// 	CameraOffset.X -= bShouldCrouch ?  FPCameraOffset: -FPCameraOffset;
	// 	FirstPersonCamera->SetRelativeLocation(CameraOffset);
	// }
}

void AShooterCharacter::Jump()
{
	// 若处于蹲伏状态，先取消蹲伏
	if (bCrouching)
	{
		bCrouching = false;
		ApplyCrouchPhysics(false);
		// 服务器需同步状态（若在服务器端）
		if (HasAuthority())
		{
			OnRep_IsCrouching(); // 触发客户端同步
		}
	}

	Super::Jump();
}
